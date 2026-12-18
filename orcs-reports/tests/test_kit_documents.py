import io
from uuid import UUID
from flask import Flask
from PIL import Image
import pytest
from kit_documents import BUCKET, FILE_LIMIT, register_document_routes

KIT='10101010-1010-1010-1010-101010101010'
OTHER='20202020-2020-2020-2020-202020202020'
PDF=b'%PDF-1.4\nDummy evidence only.\n%%EOF\n'


class FakeStorageResponse:
    def __init__(self, code, json_data=None, content=b''):
        self.status_code=code
        self.ok=code<300
        self.data=json_data
        self.content=content

    def json(self):
        return self.data


@pytest.fixture
def docs():
    from flask import request
    app=Flask(__name__)
    saved={}

    def overview(method, path, payload):
        assert (method,path,payload)==('POST','rpc/orcs_sst_kit_overview',{})
        return {'is_admin': request.headers.get('Authorization')=='Bearer admin',
                'kits':[{'id':KIT},{'id':OTHER}]}

    def store(method,path,**kwargs):
        if path=='object/list/'+BUCKET:
            prefix=kwargs['json']['prefix']+'/'
            return FakeStorageResponse(200,[{'name':name.rsplit('/',1)[1],'metadata':{'size':len(data)}}
                                            for name,data in saved.items() if name.startswith(prefix)])
        if method=='POST':
            saved[path.split(BUCKET+'/',1)[1]]=kwargs['data']
            assert kwargs['headers']['x-upsert']=='false'
            return FakeStorageResponse(200)
        key=path.split(BUCKET+'/',1)[1]
        return FakeStorageResponse(200,content=saved[key]) if key in saved else FakeStorageResponse(404)

    register_document_routes(app,overview,store)
    return app.test_client(),saved


def test_private_upload_list_and_download(docs):
    client,storage=docs
    admin={'Authorization':'Bearer admin'}
    path=f'/api/sst-kits/{KIT}/documents'
    r=client.post(path,headers=admin,data={'file':(io.BytesIO(PDF),'Warehouse receipt.pdf')})
    assert r.status_code==201
    document=r.json['document']
    assert document['filename']=='Warehouse_receipt.pdf'
    assert f'{KIT}/{document["id"]}' in storage
    assert client.get(path,headers=admin).json['documents'][0]['id']==document['id']
    r=client.get(f'{path}/{document["id"]}',headers=admin)
    assert r.status_code==200 and r.data==PDF
    assert 'attachment' in r.headers['Content-Disposition']
    assert r.headers['Cache-Control']=='private, no-store'
    assert client.get(f'/api/sst-kits/{OTHER}/documents',headers=admin).json['documents']==[]
    assert client.get(f'/api/sst-kits/{OTHER}/documents/{document["id"]}',headers=admin).status_code==404
    assert client.get(f'/api/sst-kits/{UUID(int=3)}/documents',headers=admin).status_code==404


def test_blocks_technician_and_unsafe_uploads(docs):
    client,storage=docs
    path=f'/api/sst-kits/{KIT}/documents'
    admin={'Authorization':'Bearer admin'}
    tech={'Authorization':'Bearer technician'}
    assert client.get(path).status_code==401
    assert client.get(path,headers=tech).status_code==403
    assert client.get(path+'/'+'a'*32+'_test.pdf',headers=tech).status_code==403
    assert client.post(path,headers=tech,data={'file':(io.BytesIO(PDF),'test.pdf')}).status_code==403
    assert client.post(path,headers=admin,data={'file':(io.BytesIO(b'<script>'), 'test.pdf')}).status_code==400
    assert client.post(path,headers=admin,data={'file':(io.BytesIO(b'a'*(FILE_LIMIT+1)), 'large.pdf')}).status_code==400
    assert storage=={}
    buf=io.BytesIO()
    Image.new('RGB',(20,20)).save(buf,'PNG')
    buf.seek(0)
    r=client.post(path,headers=admin,data={'file':(buf,'photo.jpg')})
    assert r.status_code==201 and r.json['document']['filename']=='photo.png'
