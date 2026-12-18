import io
from PIL import Image
from app import app
from flask import Flask
from inventory import register_routes


def test_wjs_install_filename_and_photos():
    data = {'kind': 'INSTALLATION', 'place': 'Dummy location', 'rdl': 'RDL: 00123',
            'unit_sn': 'EMONJC123456', 'wjs_template': 'Installation at [Store Name].'}
    for field in ('store_front_photo', 'wjs_serial_photo', 'call_completion_photo'):
        img = io.BytesIO()
        Image.new('RGB', (20, 20), 'white').save(img, 'PNG')
        img.seek(0)
        data[field] = (img, 'dummy.png')
    with app.test_client() as client:
        result = client.post('/api/generate', data=data)
        assert result.status_code == 200
        assert result.json['pdf_filename'] == 'WJS INSTALL RDL: 00123.pdf'
        assert sum(bool(s['image']) for s in result.json['sections']) == 3
        sections = result.json['sections']
        sections[0]['text'] = 'Edited after the report was generated.'
        response = client.post('/api/pdf', json={'sections': sections})
        assert response.status_code == 200 and response.data.startswith(b'%PDF')


def test_wjs_inventory_confirmation_does_not_require_call_reference():
    calls = []

    def cloud(method, path, payload=None):
        calls.append((method, path, payload))
        return {'status': 'Installed'}

    test_app = Flask(__name__)
    register_routes(test_app, cloud)
    with test_app.test_client() as client:
        uid = '11111111-1111-1111-1111-111111111111'
        data = {'action': 'install', 'request_id': uid,
                'data': {'id': uid, 'revision': 1, 'rdl': '00123'}}
        assert client.post('/api/inventory/action', json=data).status_code == 200
        assert calls[-1][2]['p_data']['call_ref'] == ''
        assert calls[-1][2]['p_data']['rdl'] == '00123'
        assert client.post('/api/inventory/action', json={**data, 'action': 'uninstall'}).status_code == 400
