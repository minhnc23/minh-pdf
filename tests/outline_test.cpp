// Kiểm thử đoán và ghi mục lục. Tham số: <thư mục tạm> <thư mục PDF mẫu>
#include "../src/doc.h"
#include <cstdio>
static int fails = 0;
#define CHECK(x) do { bool k = (x); if (!k) { ++fails; printf("FAIL %s\n", #x); } } while (0)
static std::string dump(const std::vector<OutlineItem>& v) {
    std::string s;
    for (auto& o : v) s += std::string(o.depth * 2, ' ') + utf16to8(o.title) + " | " + std::to_string(o.page + 1) + "\n";
    return s;
}
int wmain(int argc, wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);
    pdfInit();
    std::wstring dir = argv[1], in = argv[2];
    struct { const wchar_t* f; const char* want; } t[] = {
        {L"thesis.pdf", "LỜI MỞ ĐẦU | 2\nCHƯƠNG 1: TỔNG QUAN VỀ HỆ THỐNG | 3\n  1.1. Bối cảnh | 3\n    1.1.1. Hiện trạng | 3\n  1.2. Mục tiêu | 4\nCHƯƠNG 2: THIẾT KẾ | 5\n  2.1. Kiến trúc | 5\nKẾT LUẬN | 6\nPHỤ LỤC A: BẢNG SỐ LIỆU | 7\nPHỤ LỤC B: BẢN VẼ | 8\n"},
        {L"contract.pdf", "Điều 1. Phạm vi công việc | 1\nĐiều 2. Giá trị hợp đồng | 1\nĐiều 3. Tiến độ | 2\nĐiều 4. Nghiệm thu | 2\nPHỤ LỤC 01: BẢNG KHỐI LƯỢNG | 3\nPHỤ LỤC 02: DANH SÁCH NHÂN SỰ | 4\n"},
        {L"toc.pdf", "MỤC LỤC | 2\nChương 1. Mở đầu | 3\n  1.1 Phạm vi áp dụng | 3\n  1.2 Thuật ngữ | 4\nChương 2. Yêu cầu kỹ thuật | 5\n  2.1 Vật liệu | 5\n  2.2 Thi công | 6\nPhụ lục A. Mẫu biên bản | 7\n"},
        {L"sizes.pdf", "Overview | 1\n  Overview in detail | 1\nResults | 2\n  Results in detail | 2\n"},
        {L"plain.pdf", ""}};
    for (auto& x : t) {
        auto d = std::make_shared<Doc>();
        CHECK(d->open(in + L"/" + x.f, "") == OpenResult::Ok);
        auto v = d->guessOutline();
        std::string got = dump(v);
        if (got != x.want) { ++fails; printf("FAIL %ls\n--- có:\n%s--- cần:\n%s", x.f, got.c_str(), x.want); }
        if (v.empty()) continue;
        std::wstring before = d->pageText(1), er, f = dir + L"/ol_" + x.f;
        CHECK(d->outline().empty() && d->setOutline(v) && d->modified() && dump(d->outline()) == got && d->pageText(1) == before);
        CHECK(d->saveTo(f, false, &er));
        auto e = std::make_shared<Doc>();
        CHECK(e->open(f, "") == OpenResult::Ok && dump(e->outline()) == got && e->outline()[1].y > 0);
        // Thay bằng mục lục khác, rồi xoá hết, rồi hoàn tác.
        std::vector<OutlineItem> w{{L"Một (a) \\ <b>", 0, 0, true, 700}, {L"Hai", 1, 1, false}, {L"Web", -1, 0, false, -1, "https://example.com/a(b)?x=1"}};
        CHECK(e->setOutline(w) && dump(e->outline()) == dump(w));
        // Ghi lại nhiều lần không làm lệch vị trí hay mất liên kết web.
        for (int i = 0; i < 3; ++i) CHECK(e->setOutline(e->outline()));
        CHECK(e->outline()[0].y == 700 && e->outline()[2].uri == w[2].uri);
        for (int i = 0; i < 3; ++i) CHECK(e->undo());
        CHECK(e->setOutline({}) && e->outline().empty());
        CHECK(e->undo() && dump(e->outline()) == dump(w) && e->undo() && dump(e->outline()) == got);
        CHECK(e->rotatePages({0}, 1) && dump(e->outline()) == got);
    }
    printf(fails ? "%d FAILED\n" : "ALL PASSED\n", fails);
    return fails != 0;
}
