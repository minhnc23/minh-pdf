"""Kiểm thử ocr.exe: dựng một trang có chữ tiếng Việt và tiếng Anh, nhận dạng rồi đếm ký tự sai.
Dùng: python tests/ocr_test.py <lệnh wine> <thư mục có ocr.exe và vie.traineddata>"""
import struct, subprocess, sys, unicodedata
from PIL import Image, ImageDraw, ImageFont

TEXT = ["CỘNG HÒA XÃ HỘI CHỦ NGHĨA VIỆT NAM", "Độc lập - Tự do - Hạnh phúc", "Giá thuê là 12.500.000 đồng mỗi tháng, thanh toán trước ngày 05.",
        "Người thuê có trách nhiệm giữ gìn tài sản, trả tiền điện nước đúng hạn.", "Please review the attached invoice before Friday, January 15th."]
im = Image.new("L", (2480, 1200), 255)
font = ImageFont.truetype("/usr/share/fonts/truetype/liberation/LiberationSerif-Regular.ttf", 50)
for i, s in enumerate(TEXT):
    ImageDraw.Draw(im).text((230, 200 + i * 100), s, font=font, fill=30)
page = struct.pack("<3i", im.width, im.height, 300) + im.tobytes()
# Hai trang liên tiếp trong cùng một tiến trình, như lúc dùng thật.
out = subprocess.run([sys.argv[1], "./ocr.exe", ".", "vie"], input=page * 2, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, cwd=sys.argv[2], timeout=120).stdout.decode("utf8").splitlines()
assert out[0].strip() == "READY" and [l.strip() for l in out].count("END") == 2, out[:5]
lines = []
for l in out[:[x.strip() for x in out].index("END")]:
    if l.startswith("L "): lines.append([])
    elif l.startswith("W "): lines[-1].append(l.split("\t", 1)[1].strip())
got, want = "\n".join(" ".join(x) for x in lines), "\n".join(TEXT)
got = unicodedata.normalize("NFC", got)
row = list(range(len(got) + 1))
for i, a in enumerate(want, 1):
    new = [i]
    for j, b in enumerate(got, 1): new.append(min(row[j] + 1, new[-1] + 1, row[j - 1] + (a != b)))
    row = new
print(f"OCR: sai {row[-1]}/{len(want)} ký tự")
assert row[-1] <= len(want) * 0.02, got
