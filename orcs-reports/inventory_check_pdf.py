"""A read-only, printable snapshot of the browser's selected inventory comparison."""
import html
import re
from io import BytesIO

from reportlab.lib import colors
from reportlab.lib.pagesizes import landscape, letter
from reportlab.lib.styles import ParagraphStyle
from reportlab.platypus import SimpleDocTemplate, Paragraph, Spacer, Table, TableStyle

LABELS = {'match': 'SN match', 'missing': 'Missing in ORCS', 'extra': 'Extra in ORCS'}

def clean_text(value, limit, required=False):
    if not isinstance(value, str) or len(value) > limit or (required and not value.strip()):
        raise ValueError('Invalid comparison field. Compare again before exporting.')
    return value.strip()

def make_inventory_check_pdf(data):
    if not isinstance(data, dict):
        raise ValueError('Compare your inventory before exporting.')
    name = clean_text(data.get('name'), 150, True)
    checked = clean_text(data.get('checked_at'), 100, True)
    complete = data.get('complete')
    rows = data.get('rows')
    if type(complete) is not bool or not isinstance(rows, list) or not 1 <= len(rows) <= 2000:
        raise ValueError('Invalid comparison. Compare again before exporting.')
    counts = dict(match=0, missing=0, extra=0, review=0)
    normal = ParagraphStyle('Body', fontName='Helvetica', fontSize=9, leading=11, textColor=colors.HexColor('#173047'), splitLongWords=True)
    bold = ParagraphStyle('Bold', parent=normal, fontName='Helvetica-Bold')
    heading = ParagraphStyle('Heading', parent=bold, fontSize=22, leading=27)
    white = ParagraphStyle('Header', parent=bold, textColor=colors.white)
    status_styles = {key: ParagraphStyle(key,parent=bold,textColor=colors.HexColor('#176137' if key=='match' else '#9a2222')) for key in LABELS}
    def p(text, style=normal):
        return Paragraph(html.escape(text).replace('\n','<br/>'), style)
    def details(value, actual=False):
        if value is None:
            return '—'
        if not isinstance(value,dict):
            raise ValueError('Invalid comparison row.')
        product = clean_text(value.get('product'), 250, True)
        cn = clean_text(value.get('cn'), 100)
        return product + '\nCN: ' + (cn or '—') + (' · '+clean_text(value.get('status'),50,True) if actual else '')
    table_rows = [[p(x,white) for x in ('Serial number','Warehouse','ORCS inventory','Result / notes')]]
    seen = set()
    for row in rows:
        if not isinstance(row,dict) or row.get('type') not in LABELS:
            raise ValueError('Invalid comparison row.')
        kind = row['type']
        sn = clean_text(row.get('serial'), 80, True)
        if sn in seen or not re.fullmatch(r'[A-Z0-9]+',sn):
            raise ValueError('Invalid or duplicate comparison serial.')
        seen.add(sn)
        warehouse, actual = row.get('warehouse'), row.get('actual')
        if (warehouse is None) != (kind=='extra') or (actual is None) != (kind=='missing') or (kind=='extra' and not complete):
            raise ValueError('Inconsistent comparison row.')
        issues, notes = row.get('issues'), row.get('notes')
        if not isinstance(issues,list) or not isinstance(notes,list) or len(issues)>10 or len(notes)>10:
            raise ValueError('Invalid comparison notes.')
        warnings = [clean_text(v,300,True) for v in issues]
        optional = [clean_text(v,300,True) for v in notes]
        counts[kind] += 1
        if kind=='match' and warnings:
            counts['review'] += 1
        outcome = [p(LABELS[kind], status_styles[kind])] + [p(v) for v in warnings+optional]
        table_rows.append([p(sn,bold),p(details(warehouse)),p(details(actual,True)),outcome])
    output = BytesIO()
    doc = SimpleDocTemplate(output, pagesize=landscape(letter), leftMargin=36, rightMargin=36,
                            topMargin=36, bottomMargin=40, title='ORCS Inventory Check', author='ORCS Reports')
    summary = f"SN match: {counts['match']}  |  Other warnings: {counts['review']}  |  Missing in ORCS: {counts['missing']}  |  Extra in ORCS: "
    summary += str(counts['extra']) if complete else 'Not checked (partial list)'
    scope = ('Complete-list comparison; extras checked.' if complete else 'Partial-list comparison; extras not checked.')
    story = [p('ORCS REPORTS  /  INVENTORY RECONCILIATION',bold), Spacer(1,6),
             p('Inventory Check',heading), Spacer(1,8),
             p('Technician (warehouse list): '+name,bold),
             p('Compared: '+checked+' (Toronto)'), Spacer(1,8),
             p(summary,bold),p(scope), Spacer(1,8),
             p('Serial number is the match criterion. Active CN is optional. This document records the comparison of warehouse and ORCS records, not independent verification of physical stock.'),
             Spacer(1,14)]
    table=Table(table_rows,colWidths=[135,184,184,205],repeatRows=1, hAlign='LEFT')
    table.setStyle(TableStyle([
        ('BACKGROUND',(0,0),(-1,0),colors.HexColor('#173047')),
        ('ROWBACKGROUNDS',(0,1),(-1,-1),[colors.white,colors.HexColor('#f0f5f6')]),
        ('VALIGN',(0,0),(-1,-1),'TOP'),('LEFTPADDING',(0,0),(-1,-1),8),
        ('RIGHTPADDING',(0,0),(-1,-1),8),('TOPPADDING',(0,0),(-1,-1),5),
        ('BOTTOMPADDING',(0,0),(-1,-1),5),('LINEBELOW',(0,0),(-1,-1),0.4,colors.HexColor('#cbd8dc'))
    ]))
    story.append(table)
    def footer(canvas, doc):
        canvas.setFont('Helvetica',8)
        canvas.setFillColor(colors.HexColor('#526a79'))
        canvas.drawString(36,22,'ORCS Reports | Inventory Check | Comparison snapshot')
        canvas.drawRightString(756,22,f'Page {doc.page}')
    doc.build(story,onFirstPage=footer,onLaterPages=footer)
    return output.getvalue()
