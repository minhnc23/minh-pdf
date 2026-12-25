"""Tạo PDF mẫu cho kiểm thử (cần reportlab)."""
import sys, os
from reportlab.pdfgen import canvas
from reportlab.lib import pdfencrypt
from reportlab.pdfbase import pdfmetrics
from reportlab.pdfbase.ttfonts import TTFont
out = sys.argv[1]; os.makedirs(out, exist_ok=True)
pdfmetrics.registerFont(TTFont('D', '/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf'))
c = canvas.Canvas(out+'/sample.pdf', pagesize=(595, 842)); c.setTitle('Tài liệu mẫu'); c.setAuthor('Minh PDF')
for i, t in enumerate(['Chương 1: Giới thiệu', 'Mục 1.1: Chi tiết', 'Chương 2: Biểu mẫu'] + [f'Trang phụ {n}' for n in range(4, 13)]):
    c.bookmarkPage(f'p{i}'); c.addOutlineEntry(t, f'p{i}', 1 if i == 1 else 0)
    c.setFont('D', 22); c.setFillColorRGB(.1, .25, .5); c.drawString(60, 770, t); c.setFont('D', 11); c.setFillColorRGB(0, 0, 0)
    for k in range(12): c.drawString(60, 740-k*18, f'Dòng {k+1}: Phần mềm đọc tài liệu PDF gọn nhẹ, hỗ trợ tiếng Việt đầy đủ.')
    if i == 0:
        c.drawString(60, 500, 'Trang web: example'); c.linkURL('https://example.com/', (60, 497, 250, 513))
        c.drawString(60, 480, 'Đến chương 2'); c.linkAbsolute('', 'p2', (60, 477, 250, 493))
    if i == 2:
        c.setFillColorRGB(1, 1, 1); c.rect(50, 530, 400, 100, fill=1, stroke=0); f = c.acroForm
        f.textfield(name='ten', x=60, y=600, width=200, height=22, borderWidth=1); f.checkbox(name='dongy', x=60, y=560, size=18)
    c.showPage()
c.save()
c = canvas.Canvas(out+'/pw.pdf', encrypt=pdfencrypt.StandardEncryption('bi mat', 'chu', strength=128)); c.drawString(72, 720, 'Secret'); c.save()
