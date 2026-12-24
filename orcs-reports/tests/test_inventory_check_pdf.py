from pathlib import Path
import sys
import shutil
import subprocess
import pytest
from flask import Flask
sys.path.insert(0,str(Path(__file__).resolve().parents[1]))
from inventory import register_routes
from inventory_check_pdf import make_inventory_check_pdf

def row(sn,kind='match',product='19INCH CARMANAH SIGN'):
    return dict(serial=sn,type=kind,warehouse=None if kind=='extra' else dict(product=product,cn='L123456'),
                actual=None if kind=='missing' else dict(product=product,cn='L123456',status='Available'),
                issues=['Not found in your inventory.'] if kind=='missing' else [],notes=[])

def body(rows,complete=True):
    return dict(name='Test Technician',checked_at='Dec 24, 2026, 6:22 a.m.',complete=complete,rows=rows)

def extract(pdf,tmp_path):
    if not shutil.which('pdftotext'):
        pytest.skip('Poppler unavailable')
    dest=tmp_path/'check.pdf'
    dest.write_bytes(pdf)
    return subprocess.check_output(['pdftotext','-layout',str(dest),'-'],text=True)

def test_pdf_all_rows_and_pagination(tmp_path):
    rows=[row(f'EMONJC{i:06d}') for i in range(35)]
    rows[0]['notes']=['Optional Active CN available to add.']
    rows[0]['actual']['cn']=''
    rows[1]['issues']=['Product/model differs (SN matches).']
    rows[1]['actual']['product']='30INCH NEW CARMANAH SIGN'
    rows += [row('P1234567','missing','PIN PAD'),row('P7654321','extra','PIN PAD')]
    text=extract(make_inventory_check_pdf(body(rows)),tmp_path)
    for r in rows:assert r['serial'] in text
    for phrase in ('Test Technician','Dec 24, 2026','SN match: 35','Other warnings: 1','Missing in ORCS: 1','Extra in ORCS: 1','Optional Active CN available to add.','Page 2','physical stock'):
        assert phrase in ' '.join(text.split())

def test_partial_and_escaping(tmp_path):
    payload=body([row('P1234567',product='PIN PAD <A&B>')],False)
    text=extract(make_inventory_check_pdf(payload),tmp_path)
    assert 'Not checked (partial list)' in text
    assert 'PIN PAD <A&B>' in text

def test_invalid_rows():
    with pytest.raises(ValueError):make_inventory_check_pdf(body([row('P1234567','extra')],False))
    with pytest.raises(ValueError):make_inventory_check_pdf(body([row('P1234567'),row('P1234567')]))
    with pytest.raises(ValueError):make_inventory_check_pdf(body([]))

def test_authenticated_read_only_pdf():
    calls=[]
    def cloud(method,path,payload=None):
        calls.append((method,path,payload))
        return [{'active':True}] if path.startswith('orcs_sst_members?') else []
    app=Flask(__name__,template_folder=str(Path(__file__).resolve().parents[1]/'templates'))
    register_routes(app,cloud)
    c=app.test_client()
    assert b'Download PDF' in c.get('/inventory-check').data
    r=c.post('/api/inventory/check-pdf',json=body([row('P1234567')]))
    assert r.status_code==200 and r.mimetype=='application/pdf' and r.data.startswith(b'%PDF-')
    assert r.headers['Cache-Control']=='private, no-store'
    assert all(m=='GET' and path.startswith('orcs_sst_members?') for m,path,_ in calls)
    assert c.post('/api/inventory/check-pdf',json=body([])).status_code==400
    denied=Flask('denied')
    register_routes(denied,lambda *args:[])
    assert denied.test_client().post('/api/inventory/check-pdf',json=body([row('P1234567')])).status_code==401
