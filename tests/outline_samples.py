"""Tạo PDF mẫu cho kiểm thử mục lục. Dùng: python tests/outline_samples.py <thư mục ra>"""
import sys, pathlib
from reportlab.pdfgen import canvas
from reportlab.pdfbase import pdfmetrics
from reportlab.pdfbase.ttfonts import TTFont

F = "/usr/share/fonts/truetype/liberation/LiberationSerif-"
pdfmetrics.registerFont(TTFont("R", F + "Regular.ttf")); pdfmetrics.registerFont(TTFont("B", F + "Bold.ttf"))
out = pathlib.Path(sys.argv[1]); out.mkdir(parents=True, exist_ok=True)
BODY = "Nội dung đoạn văn này mô tả chi tiết công việc cần thực hiện trong dự án, gồm các bước"
W, H = 595, 842

class Pen:
    def __init__(self, name):
        self.c = canvas.Canvas(str(out / name), pagesize=(W, H)); self.y = H - 90; self.n = 1; self.head = None
    def line(self, s, size=13, bold=False, center=False, x=70):
        self.c.setFont("B" if bold else "R", size)
        (self.c.drawCentredString if center else self.c.drawString)(W / 2 if center else x, self.y, s); self.y -= size * 1.5
    def body(self, k=6):
        for i in range(k): self.line(BODY if i % 3 else "theo quy định tại Điều 5 của Luật và Chương 2 của Nghị định, bên nhận thầu phải")
        self.y -= 8
    def page(self):
        self.c.setFont("R", 10)
        if self.head: self.c.drawString(70, H - 40, self.head)
        self.c.drawCentredString(W / 2, 30, str(self.n)); self.c.showPage(); self.y = H - 90; self.n += 1

# 1. Luận văn: chương hai dòng, mục số, phụ lục, đầu trang lặp lại, không có trang mục lục
p = Pen("thesis.pdf"); p.head = "Luận văn tốt nghiệp"
p.line("TRƯỜNG ĐẠI HỌC MẪU", 16, True, True); p.y -= 150; p.line("BÁO CÁO TỔNG KẾT DỰ ÁN", 24, True, True); p.page()
p.line("LỜI MỞ ĐẦU", 16, True, True); p.body(12); p.page()
p.line("CHƯƠNG 1", 16, True, True); p.line("TỔNG QUAN VỀ HỆ THỐNG", 16, True, True); p.body()
p.line("1.1. Bối cảnh", 13, True); p.body(); p.line("1.1.1. Hiện trạng", 13, True); p.body(); p.page()
p.line("1. Danh sách này không phải tiêu đề, chỉ là một dòng trong bài"); p.line("1.2. Mục tiêu", 13, True); p.body(); p.page()
p.line("CHƯƠNG 2", 16, True, True); p.line("THIẾT KẾ", 16, True, True); p.line("2.1. Kiến trúc", 13, True); p.body(); p.page()
p.line("KẾT LUẬN", 16, True, True); p.body(); p.page()
p.line("PHỤ LỤC A: BẢNG SỐ LIỆU", 16, True, True); p.body(); p.page()
p.line("PHỤ LỤC B: BẢN VẼ", 16, True, True); p.body(); p.page()
p.c.save()

# 2. Hợp đồng: Điều in đậm cùng cỡ chữ, có phụ lục
p = Pen("contract.pdf")
p.line("HỢP ĐỒNG THI CÔNG", 13, True, True); p.body(4)
for i, s in enumerate(["Phạm vi công việc", "Giá trị hợp đồng", "Tiến độ", "Nghiệm thu"], 1):
    p.line(f"Điều {i}. {s}", 13, True); p.body(8)
    if i % 2 == 0: p.page()
p.line("PHỤ LỤC 01", 13, True, True); p.line("BẢNG KHỐI LƯỢNG", 13, True, True); p.body(); p.page()
p.line("PHỤ LỤC 02: DANH SÁCH NHÂN SỰ", 13, True, True); p.body(); p.page()
p.c.save()

# 3. Có trang mục lục in sẵn, đánh số lệch hai trang, phụ lục không có trong mục lục
p = Pen("toc.pdf"); p.line("SỔ TAY KỸ THUẬT", 26, True, True); p.page()
toc = [("Chương 1. Mở đầu", 1, 70), ("1.1 Phạm vi áp dụng", 1, 90), ("1.2 Thuật ngữ", 2, 90), ("Chương 2. Yêu cầu kỹ thuật", 3, 70), ("2.1 Vật liệu", 3, 90), ("2.2 Thi công", 4, 90)]
p.line("MỤC LỤC", 16, True, True)
for s, k, x in toc:
    p.c.setFont("R", 13); w = p.c.stringWidth(s, "R", 13); n = int((500 - x - w) / 3.25)
    p.c.drawString(x, p.y, s + " " + "." * n); p.c.drawRightString(525, p.y, str(k)); p.y -= 20
p.page()
for k in range(1, 5):
    for s, q, _ in toc:
        if q == k: p.line(s, 16 if s[0] == "C" else 13, True); p.body(5)
    p.page()
p.line("Phụ lục A. Mẫu biên bản", 16, True); p.body(); p.page()
p.c.save()

# 4. Tiếng Anh, chỉ phân biệt bằng cỡ chữ
p = Pen("sizes.pdf")
for a in ["Overview", "Results"]:
    p.line(a, 22, False); 
    for i in range(3): p.line("This paragraph explains the background of the project and the work that was done")
    p.line(a + " in detail", 17, False)
    for i in range(6): p.line("More text follows here so that the body size is clearly the most common size used")
    p.page()
p.c.save()

# 5. Chỉ có đoạn văn: không được bịa ra tiêu đề
p = Pen("plain.pdf"); p.body(20); p.page(); p.body(20); p.page(); p.c.save()
