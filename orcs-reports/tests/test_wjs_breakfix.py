import io
from PIL import Image
from app import app


def test_component_repair_generates_report_and_pdf_without_panel_serials():
    photo = io.BytesIO()
    Image.new('RGB', (20, 20), 'white').save(photo, 'PNG')
    photo.seek(0)
    with app.test_client() as client:
        response = client.post('/api/generate', data={
            'kind': 'BREAKFIX WJS', 'wjs_bf_mode': 'repair',
            'place': 'Test Store', 'rdl': '12345',
            'details': 'Replaced a defective transceiver and tested the sign.',
            'materials': 'Transceiver: L61', 'custom': 'CAT5 patch cable',
            'additional_photos': (photo, 'repair.png'),
            'old_sn': 'STALE-SERIAL',
        })
        assert response.status_code == 200
        result = response.get_json()
        assert result['pdf_filename'] == 'WJS Breakfix RDL: 12345.pdf'
        assert result['extracted']['units'] == []
        for text in ('The WJS panel was not replaced.', 'Transceiver: L61', 'CAT5 patch cable', 'tested the sign'):
            assert text in result['plain']
        for text in ('Old WJS', 'New WJS', 'STALE-SERIAL', 'After installing the replacement WJS'):
            assert text not in result['plain']
        assert any(section['image'] for section in result['sections'])
        pdf = client.post('/api/pdf', json={'sections': result['sections']})
        assert pdf.status_code == 200 and pdf.data.startswith(b'%PDF')


def test_panel_replacement_still_requires_old_and_new_serials():
    data = {'kind': 'BREAKFIX WJS', 'wjs_bf_mode': 'replace',
            'place': 'Test Store', 'rdl': 'RDL: 00123', 'old_sn': 'OLD1'}
    with app.test_client() as client:
        missing = client.post('/api/generate', data=data)
        assert missing.status_code == 400
        assert 'New WJS serial' in missing.get_json()['error']
        generated = client.post('/api/generate', data={**data, 'new_sn': 'NEW2'})
        assert generated.status_code == 200
        assert generated.get_json()['pdf_filename'] == 'WJS Breakfix RDL: 00123.pdf'
        assert 'Old WJS\nS/N: OLD1' in generated.get_json()['plain']
        assert 'New WJS\nS/N: NEW2' in generated.get_json()['plain']
        assert client.post('/api/generate', data={**data, 'wjs_bf_mode': ''}).status_code == 400
