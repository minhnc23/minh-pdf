# Minh PDF

Phần mềm đọc, chú thích và sắp xếp PDF cho Windows 10/11 (64-bit). Viết bằng C++ thuần Win32 và PDFium, bộ cài khoảng 6 MB.

**Tải về:** [bản mới nhất](https://github.com/minhnc23/minh-pdf/releases/latest). Bộ cài không cần quyền quản trị. Bộ cài chưa có chứng thư ký số nên Windows SmartScreen có thể hiện cảnh báo ở lần cài đầu.

## Tính năng

- **Đọc:** nhiều thẻ, thumbnail, mục lục, cuộn liền hoặc từng trang, hai trang, xoay, toàn màn hình, trang tối và màu giấy, đọc to, nhớ trang đang đọc.
- **Tìm và sao chép:** tìm tiếng Việt có dấu hoặc không dấu, chọn chữ qua nhiều trang, chụp vùng thành ảnh.
- **Chú thích:** tô sáng chữ hoặc một vùng bất kỳ, gạch chân, gạch ngang, gạch sóng, ghi chú, chữ, bút vẽ, hình, mũi tên, ảnh, chữ ký vẽ tay, tẩy, hoàn tác.
- **Biểu mẫu:** điền ô chữ, ô chọn; làm phẳng.
- **Trang:** xoay cả tài liệu hoặc chỉ các trang đang chọn, xoá, kéo thả sắp xếp, chèn trang trắng, PDF hoặc ảnh, trích, tách từ trang đến trang, chia đều, ghép.
- **Scan sang PDF:** chọn hoặc kéo thả nhiều ảnh, TIFF nhiều trang; làm sạch nền giấy, đen trắng, khổ A4.
- **Nhận dạng chữ (OCR):** tiếng Việt và tiếng Anh, chạy ngay trên máy, không gửi file đi đâu; trang scan tìm và sao chép chữ được.
- **Bookmark:** tự tạo mục lục từ chương, mục, điều, phụ lục hoặc trang mục lục in sẵn; xem lại và sửa trước khi ghi. Chuột phải vào trang để thêm bookmark tại chỗ đó, chuột phải vào bookmark để đổi tên hoặc xoá.
- **Trợ lý:** hỏi, tóm tắt, dịch tài liệu qua Claude Code (xem bên dưới).
- **Khác:** in, xuất PNG và chữ, file đính kèm, bỏ mật khẩu (khi có quyền), đo khoảng cách.

Chưa có: ký số bằng chứng thư, kiểm tra chữ ký số, đặt mật khẩu, biểu mẫu XFA và JavaScript. Khi ghép hoặc trích trang có biểu mẫu, các ô vẫn hiện nhưng không điền tiếp được trong file mới.

## Trợ lý

Trợ lý gọi [Claude Code](https://code.claude.com/docs/en/setup) do chính người dùng cài và đăng nhập trên máy của mình. Phần mềm không kèm Claude Code, không có bước đăng nhập, không đọc hay lưu thông tin đăng nhập. Nó chỉ chạy khi Claude Code đang đăng nhập bằng tài khoản claude.ai, và dừng nếu phát hiện API key hoặc phần dùng thêm có tính tiền. Muốn chặn hẳn phần dùng thêm, tắt Usage credits trong [cài đặt tài khoản](https://claude.ai/settings/usage).

Khi gửi câu hỏi, chữ trong tài liệu (hoặc đoạn đang chọn) được gửi tới Anthropic. Các tính năng khác, kể cả OCR, chạy hoàn toàn trên máy.

Phần mềm này không do Anthropic làm ra hay bảo trợ. Ai muốn phân phối lại hãy đọc [điều khoản của Claude Code](https://code.claude.com/docs/en/legal-and-compliance).

## Build

Trên Ubuntu 24.04:

```sh
sudo apt install g++-mingw-w64-x86-64-posix nsis wine cmake ninja-build fonts-liberation
sh tools/get_pdfium.sh     # tải PDFium, kiểm tra SHA-256
sh tools/get_ocr.sh        # dựng Tesseract, khoảng 2 phút
make installer             # dist/MinhPDF-<phiên bản>-Setup.exe
make test                  # kiểm thử lõi, cần python3, reportlab và pillow
```

## Phát hành bản mới

1. Sửa số phiên bản ở cả hai dạng trong `src/version.h`.
2. Viết ghi chú vào `notes/vX.Y.Z.md`; nội dung này hiện trong hộp thoại cập nhật.
3. Commit và đẩy lên `main`.

GitHub Actions sẽ build, kiểm thử và tự tạo bản phát hành nếu phiên bản đó chưa có. Phần mềm kiểm tra mỗi ngày một lần và chỉ cài khi người dùng đồng ý, sau khi file tải về khớp mã SHA-256 do GitHub công bố.

## Giấy phép thành phần

PDFium (BSD/Apache-2.0), Tesseract (Apache-2.0), Leptonica (BSD) và Lucide (ISC). Xem `THIRD_PARTY.txt`.
