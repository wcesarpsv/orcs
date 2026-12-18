import io
from unittest.mock import patch

from docx import Document
from PIL import Image
from app import app
from test_sst_pm import payload


def photo():
    buf = io.BytesIO()
    Image.new('RGB', (30, 30), 'white').save(buf, 'PNG')
    buf.seek(0)
    return buf, 'test.png'


def test_service_reports_pdf_names_and_required_fields():
    with app.test_client() as client:
        base = {'place': 'Test Site', 'rdl': 'RDL: 00123', 'details': 'Original notes.'}
        pm = client.post('/api/generate', data={
            **base, 'kind': 'PM', 'key_status': 'Yes', 'additional_photos': photo(),
        }).get_json()
        assert pm['pdf_filename'] == 'PM RDL: 00123.pdf'
        assert pm['locked_indices'] == [len(pm['sections']) - 1]
        assert 'key was successfully collected' in pm['sections'][-1]['text']
        assert any(section['image'] for section in pm['sections'])
        assert client.post('/api/generate', data={**base, 'kind': 'PM'}).status_code == 400
        removal = client.post('/api/generate', data={
            **base, 'kind': 'DEINSTALLATION', 'unit_sn': 'EMONJC123456',
        }).get_json()
        assert removal['pdf_filename'] == 'WJS Deinstall RDL: 00123.pdf'
        assert 'EMONJC123456' in removal['plain']
        assert client.post('/api/generate', data={**base, 'kind': 'SST Install'}).status_code == 400
        install = client.post('/api/generate', data={
            **base, 'kind': 'SST Install',
            'sst_front_photo': photo(), 'sst_call_clear_photo': photo(), 'sst_id_photo': photo(),
        }).get_json()
        assert install['pdf_filename'] == 'SST Install RDL: 00123.pdf'
        assert sum(bool(section['image']) for section in install['sections']) == 3
        install['sections'][0]['text'] = 'Edited after preview.'
        assert client.post('/api/pdf', json={'sections': install['sections']}).data.startswith(b'%PDF')


def test_sst_pm_notes_slot_does_not_remove_required_records():
    data = payload()
    with app.test_client() as client:
        result = client.post('/api/sst-pm/report', json=data).get_json()
        assert result['pdf_filename'] == 'SST PM RDL: 44483.pdf'
        assert result['sections'][result['edit_index']]['text'] == ''
        assert 'data-report-narrative' in result['html']
        data.update(notes='Edited notes.', format='pdf')
        pdf = client.post('/api/sst-pm/report', json=data)
        assert pdf.status_code == 200 and pdf.data.startswith(b'%PDF')
        data['components'][1].update(test='Failed', reason='Did not pass check')
        with patch('app.sst_cloud_request') as cloud:
            assert client.post('/api/sst-pm/save', json=data).status_code == 400
            cloud.assert_not_called()


def test_expenses_pdf_and_word_keep_reimbursement_totals():
    data = {'recipient': 'Test Recipient', 'currency': 'CAD', 'include_excluded': True,
            'rows': [{'Receipt': 'test.jpg', 'Date': '2026-11-14', 'Merchant': 'Store',
                      'Category': 'Company Supplies', 'Currency': 'CAD', 'Receipt Total': '20.10',
                      'Excluded Amount': '2.10', 'Notes': 'Personal item'}]}
    with app.test_client() as client:
        preview = client.post('/api/expenses/report', json=data).get_json()
        assert preview['pdf_filename'] == 'Expense Report - CAD.pdf'
        assert preview['total'] == 18.0 and preview['excluded'] == 2.10
        assert 'data-report-narrative' in preview['html']
        assert preview['edit_index'] == len(preview['sections']) - 1
        edit = {**data, 'closing': 'Edited closing.'}
        docx = client.post('/api/expenses/report', json={**edit, 'format': 'docx'})
        assert docx.status_code == 200
        doc = Document(io.BytesIO(docx.data))
        assert len(doc.tables) == 3
        assert any(p.text == 'Edited closing.' for p in doc.paragraphs)
        assert client.post('/api/expenses/report', json={**edit, 'format': 'pdf'}).data.startswith(b'%PDF')
