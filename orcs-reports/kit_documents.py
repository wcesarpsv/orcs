"""Private documents attached to a specific SST BreakFix kit."""
import os
import re
from io import BytesIO
from pathlib import PurePath
from urllib.parse import quote
from uuid import uuid4

import requests
from flask import jsonify, request, send_file
from PIL import Image, UnidentifiedImageError
from werkzeug.utils import secure_filename

BUCKET = 'orcs-sst-kit-documents'
FILE_LIMIT = 3 * 1024 * 1024
PAGE_SIZE = 50
DOCUMENT_NAME = re.compile(r'[0-9a-f]{32}_[A-Za-z0-9_-][A-Za-z0-9_.-]{0,119}\.(?:pdf|jpg|png)', re.ASCII)
CONTENT_TYPES = {'.pdf':'application/pdf','.jpg':'image/jpeg','.png':'image/png'}


def file_contents(file):
    if not file or not file.filename:
        raise ValueError('Choose a PDF, JPEG or PNG file.')
    data = file.stream.read(FILE_LIMIT + 1)
    if not data or len(data) > FILE_LIMIT:
        raise ValueError('Choose a non-empty file no larger than 3 MB.')
    if re.match(rb'%PDF-[0-9]\.[0-9](?:[\r\n ]|$)', data) and b'%%EOF' in data[-2048:]:
        suffix = '.pdf'
    else:
        try:
            with Image.open(BytesIO(data), formats=['JPEG','PNG']) as img:
                suffix = {'JPEG':'.jpg','PNG':'.png'}[img.format]
                if img.width * img.height > 40_000_000:
                    raise ValueError('Photo dimensions are too large. Use a smaller image.')
                img.verify()
        except (UnidentifiedImageError, OSError, Image.DecompressionBombError, KeyError, SyntaxError) as exc:
            raise ValueError('Only valid PDF, JPEG or PNG files can be attached.') from exc
    name = secure_filename(PurePath(file.filename.replace('\\','/')).stem).strip('._-')[:100] or 'document'
    return data, name+suffix, CONTENT_TYPES[suffix]


def storage(method, path, **kwargs):
    url = os.environ.get('SUPABASE_URL','').rstrip('/')
    key = os.environ.get('SUPABASE_PUBLISHABLE_KEY','')
    auth = request.headers.get('Authorization','')
    if not url or not key:
        raise RuntimeError('Storage not configured')
    headers = {'apikey':key,'Authorization':auth,**kwargs.pop('headers',{})}
    return requests.request(method,url+'/storage/v1/'+path,headers=headers,timeout=25,allow_redirects=False,**kwargs)


def register_document_routes(app, cloud, store=storage):
    route='/api/sst-kits/<uuid:kit_id>/documents'

    def authorize(kit_id):
        auth=request.headers.get('Authorization','')
        if not auth.startswith('Bearer ') or not auth[7:].strip():
            return jsonify(error='Sign in with your ORCS Reports account.'),401
        try:
            overview=cloud('POST','rpc/orcs_sst_kit_overview',{})
        except PermissionError:
            return jsonify(error='Sign in again to access kit documents.'),401
        if not isinstance(overview,dict) or overview.get('is_admin') is not True:
            return jsonify(error='Kit administrator access required.'),403
        if not any(str(kit.get('id'))==str(kit_id) for kit in overview.get('kits',[])):
            return jsonify(error='SST kit not found.'),404

    def error(status, message):
        return jsonify(error=message),status

    def upstream(response, *, downloading=False):
        if response.status_code in (401,403):
            return error(403,'Kit administrator access required.')
        if downloading and response.status_code in (400,404):
            return error(404,'Document not found in this kit.')
        return error(502,'Document storage is unavailable. Try again.')

    @app.after_request
    def no_document_cache(response):
        if request.path.startswith('/api/sst-kits/') and '/documents' in request.path:
            response.headers['Cache-Control']='private, no-store'
            response.headers['X-Content-Type-Options']='nosniff'
        return response

    @app.get(route)
    def kit_documents(kit_id):
        try:
            if (denied:=authorize(kit_id)) is not None:
                return denied
            offset=int(request.args.get('offset','0'))
            if not 0<=offset<=10000:
                raise ValueError('Invalid document page.')
            response=store('POST','object/list/'+BUCKET,json={
                'prefix':str(kit_id),'limit':PAGE_SIZE+1,'offset':offset,
                'sortBy':{'column':'created_at','order':'desc'},
            })
            if not response.ok:
                return upstream(response)
            rows=response.json()
            documents=[]
            for row in rows[:PAGE_SIZE]:
                name=row.get('name','')
                if not DOCUMENT_NAME.fullmatch(name):
                    continue
                meta=row.get('metadata') or {}
                documents.append(dict(id=name,filename=name[33:],size=meta.get('size'),created_at=row.get('created_at')))
            return jsonify(documents=documents,next_offset=offset+PAGE_SIZE if len(rows)>PAGE_SIZE else None)
        except ValueError:
            return error(400,'Invalid document page.')
        except (requests.RequestException, RuntimeError, TypeError, AttributeError):
            return error(502,'Document storage is unavailable. Try again.')

    @app.post(route)
    def attach_kit_document(kit_id):
        try:
            if (denied:=authorize(kit_id)) is not None:
                return denied
            if request.content_length and request.content_length > FILE_LIMIT + 65536:
                return error(413,'Choose a file no larger than 3 MB.')
            data,name,mimetype=file_contents(request.files.get('file'))
            object_name=uuid4().hex+'_'+name
            path='object/'+BUCKET+'/'+str(kit_id)+'/'+quote(object_name,safe='')
            response=store('POST',path,data=data,headers={'Content-Type':mimetype,'x-upsert':'false'})
            if not response.ok:
                return upstream(response)
            return jsonify(document=dict(id=object_name,filename=name,size=len(data))),201
        except ValueError as exc:
            return error(400,str(exc))
        except (requests.RequestException, RuntimeError):
            return error(502,'Document storage is unavailable. Try again.')

    @app.get(route+'/<name>')
    def download_kit_document(kit_id,name):
        try:
            if (denied:=authorize(kit_id)) is not None:
                return denied
            if not DOCUMENT_NAME.fullmatch(name):
                return error(404,'Document not found in this kit.')
            path='object/authenticated/'+BUCKET+'/'+str(kit_id)+'/'+quote(name,safe='')
            response=store('GET',path)
            if not response.ok:
                return upstream(response,downloading=True)
            suffix=PurePath(name).suffix
            return send_file(BytesIO(response.content),mimetype=CONTENT_TYPES[suffix],as_attachment=True,download_name=name[33:])
        except (requests.RequestException, RuntimeError):
            return error(502,'Document storage is unavailable. Try again.')
