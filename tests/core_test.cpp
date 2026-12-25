// Kiểm thử lõi, chạy ở dạng console: core_test.exe <thư mục tạm>
#include "../src/doc.h"
#include <algorithm>
#include <cstdio>
static int fails = 0;
#define CHECK(x) do { bool ok_ = (x); printf("%s %s\n", ok_ ? "ok  " : "FAIL", #x); if (!ok_) ++fails; } while (0)
static size_t diffPx(const Pixels& a, const Pixels& b) { size_t n = 0; for (size_t i = 0; i < a.px.size() && i < b.px.size(); ++i) n += (a.px[i] ^ b.px[i]) & 0xFFFFFF ? 1 : 0; return n; }
static void bmp(const char* f, const Pixels& p) {
    FILE* o = fopen(f, "wb"); if (!o) return;
    BITMAPFILEHEADER h{0x4D42, (DWORD)(54 + p.px.size() * 4), 0, 0, 54}; BITMAPINFOHEADER i{40, p.w, -p.h, 1, 32, 0, 0, 0, 0, 0, 0};
    fwrite(&h, 14, 1, o); fwrite(&i, 40, 1, o); fwrite(p.px.data(), 4, p.px.size(), o); fclose(o);
}
int wmain(int argc, wchar_t** argv) {
    std::wstring dir = argc > 1 ? argv[1] : L"."; dir += L"\\";
    pdfInit();
    auto D = [&](int pg, Doc& d) { Pixels p; d.render(pg, 595, 842, 0, 0, 595, 842, 0, PageColors::Normal, false, false, p); return p; };
    std::vector<int> r;
    CHECK(parsePageRange(L"1-3, 5", 6, r) && r == (std::vector<int>{0, 1, 2, 4}));
    CHECK(!parsePageRange(L"1-9", 6, r) && !parsePageRange(L"a", 6, r) && !parsePageRange(L"", 6, r));
    Affine m{2, 1, -1, 3, 5, 6}; PtD q = m.map(3, 4), z = m.inverse().map(q.x, q.y);
    CHECK(std::abs(z.x - 3) < 1e-9 && std::abs(z.y - 4) < 1e-9);

    auto d = std::make_shared<Doc>();
    CHECK(d->createEmpty() && d->insertBlank(0, 595, 842) && d->insertBlank(1, 595, 842) && d->insertBlank(2, 400, 400));
    CHECK(d->pageCount() == 3 && d->modified());
    Pixels p0 = D(0, *d);
    int t = d->addText(0, {60, 780}, L"Xin chào tiếng Việt: Đặng Thuỳ Trâm\nDòng thứ hai ươ ệ", RGB(200, 0, 0), 18, 0);
    CHECK(t >= 0 && diffPx(p0, D(0, *d)) > 300);
    auto a = d->annots(0);
    CHECK(a.size() == 1 && a[0].kind == "text" && a[0].fontSize == 18 && a[0].color == RGB(200, 0, 0) && a[0].text.find(L"tiếng Việt") != std::wstring::npos);
    CHECK(d->undo() && d->annots(0).empty() && diffPx(p0, D(0, *d)) == 0);
    CHECK(d->redo() && d->annots(0).size() == 1);
    struct S { Shape s; std::vector<std::vector<PtD>> p; } sh[] = {
        {Shape::Rect, {{{60, 600}, {160, 700}}}}, {Shape::Ellipse, {{{200, 600}, {300, 700}}}}, {Shape::Line, {{{60, 500}, {160, 580}}}},
        {Shape::Arrow, {{{200, 500}, {300, 580}}}}, {Shape::Ink, {{{350, 600}, {380, 660}, {410, 590}, {440, 680}}, {{350, 550}, {440, 560}}}}};
    for (auto& s : sh) { Pixels b = D(0, *d); int i = d->addShape(0, s.s, s.p, RGB(0, 90, 200), 2.5); size_t n = diffPx(b, D(0, *d)); printf("     shape %d px=%zu\n", (int)s.s, n); CHECK(i >= 0 && n > 100); }
    { Pixels b = D(0, *d); CHECK(d->addNote(0, {500, 780}, L"Ghi chú", RGB(255, 210, 60), 0) >= 0 && diffPx(b, D(0, *d)) > 100); }
    Mark ms[] = {Mark::Highlight, Mark::Underline, Mark::Strike, Mark::Squiggly};
    for (int i = 0; i < 4; ++i) { Pixels b = D(0, *d); double y = 440 - i * 40; int k = d->addMark(0, ms[i], {{60, y + 16, 260, y}, {60, y - 4, 160, y - 18}}, i ? RGB(220, 0, 0) : RGB(255, 230, 0), L"x"); size_t n = diffPx(b, D(0, *d)); printf("     mark %d px=%zu\n", i, n); CHECK(k >= 0 && n > 100); }
    Pixels img; img.w = 40; img.h = 20; img.px.assign(800, 0); for (int i = 0; i < 800; ++i) if (i % 40 < 20) img.px[i] = 0xFF00A000;
    { Pixels b = D(0, *d); int k = d->addImage(0, {.6, .6, .9, .7}, img, 0); Pixels c = D(0, *d); size_t n = diffPx(b, c); printf("     image px=%zu\n", n); CHECK(k >= 0 && n > 6000 && n < 9000); 
      auto i = d->annots(0).back(); RcD R = i.rect; CHECK(d->moveAnnot(0, i.index, {R.l, R.t - 100, R.r, R.b - 100})); CHECK(diffPx(b, D(0, *d)) > 6000); }
    int hit = d->hitAnnot(0, {110, 650}, 2); CHECK(hit >= 0);
    std::wstring e, f = dir + L"t1.pdf";
    size_t cnt = d->annots(0).size(); Pixels keep = D(0, *d);
    CHECK(d->saveTo(f, false, &e) && !d->modified()); CHECK(d->annots(0).size() == cnt && diffPx(keep, D(0, *d)) < 400);
    WIN32_FILE_ATTRIBUTE_DATA fa{}; GetFileAttributesExW(f.c_str(), GetFileExInfoStandard, &fa); printf("     size=%lu\n", fa.nFileSizeLow); CHECK(fa.nFileSizeLow < 60000);
    bmp("t1.bmp", D(0, *d));
    CHECK(d->addNote(0, {300, 300}, L"lần hai", RGB(255, 0, 0), 0) >= 0 && d->saveTo(f, false, &e) && d->annots(0).size() == cnt + 1);
    // Trang
    CHECK(d->rotatePages({1}, 1) && d->pageSize(1).x == 842);
    CHECK(d->addText(1, d->unitToPage(1, 0).map(.1, .1), L"Trang xoay", 0, 24, 0) >= 0);
    { Pixels p; d->render(1, 842, 595, 0, 0, 842, 595, 0, PageColors::Normal, false, false, p); int top = 0, all = 0; for (int y = 0; y < 595; ++y) for (int x = 0; x < 842; ++x) if ((p.px[y * 842 + x] & 0xFFFFFF) != 0xFFFFFF) { ++all; if (y > 50 && y < 100 && x > 80 && x < 260) ++top; } printf("     rot %d/%d\n", top, all); CHECK(all > 100 && top == all); }
    CHECK(d->movePages({2}, 0) && d->pageSize(0).x == 400 && d->pageSize(2).x == 842);
    CHECK(!d->movePages({0}, 1));
    CHECK(d->deletePages({1}) && d->pageCount() == 2 && !d->deletePages({0, 1}));
    CHECK(d->undo() && d->pageCount() == 3 && d->undo() && d->pageSize(0).x == 595);
    auto n = std::make_shared<Doc>(); CHECK(n->createEmpty() && n->insertFrom(*d, {0, 2}, 0) && n->pageCount() == 2 && n->annots(0).size() == cnt + 1);
    CHECK(n->insertImagePage(L"x.png", img, 2) && n->pageCount() == 3);
    CHECK(n->flatten() && n->annots(0).empty() && n->pageCount() == 3);
    CHECK(n->search(0, L"tieng viet", {}).size() == 1);
    SearchOpts so; so.ignoreMarks = false; CHECK(n->search(0, L"tieng viet", so).empty() && n->search(0, L"TIẾNG VIỆT", so).size() == 1);
    so.matchCase = true; CHECK(n->search(0, L"TIẾNG", so).empty() && n->search(0, L"Trâm Dòng", so).size() == 1);
    SearchOpts ww; ww.wholeWord = true; CHECK(n->search(0, L"tien", ww).empty() && n->search(0, L"tien", {}).size() == 1 && n->search(0, L"tieng", ww).size() == 1);
    { auto h = n->search(0, L"dang thuy", {}); CHECK(h.size() == 1 && n->rangeText(0, h[0].start, h[0].count) == L"Đặng Thuỳ"); CHECK(n->rangeRects(0, h[0].start, h[0].count).size() == 1);
      auto R = n->rangeRects(0, h[0].start, h[0].count)[0]; int c = n->charAt(0, {R.l + 4, (R.t + R.b) / 2}, false), s, k; n->wordAt(0, c, s, k); CHECK(n->rangeText(0, s, k) == L"Đặng"); }
    if (argc > 2) { // file mẫu: form, mật khẩu, mục lục, liên kết
        std::wstring sd = argv[2]; sd += L"\\";
        // Trang lấy từ file khác phải giữ nguyên hình chữ sau khi lưu, hoàn tác và lưu lại.
        for (const wchar_t* name : {L"sample.pdf", L"pw.pdf"}) {
            Doc src; src.open(sd + name, "bi mat"); Doc m; std::vector<int> all; for (int i = 0; i < src.pageCount(); ++i) all.push_back(i);
            CHECK(m.createEmpty() && m.insertFrom(src, all, 0) && m.insertFrom(src, all, m.pageCount()));
            auto same = [&] { bool ok = true; for (int i = 0; i < m.pageCount(); ++i) { if (i % src.pageCount() == 2) continue; /* trang biểu mẫu: PDFium không chép AcroForm nên màu nền ô khác */
                size_t n = diffPx(D(i % src.pageCount(), src), D(i, m)); if (n) { printf("     trang %d lệch %zu px\n", i, n); ok = false; } } return ok; };
            CHECK(same()); CHECK(m.saveTo(dir + L"imp.pdf", false, &e) && same());
            CHECK(m.addText(0, {60, 60}, L"thêm chữ", 0, 12, 0) >= 0 && m.undo() && same());
            CHECK(m.addText(0, {60, 60}, L"thêm chữ", 0, 12, 0) >= 0 && m.saveTo(dir + L"imp.pdf", false, &e) && m.removeAnnot(0, m.annots(0).back().index) && m.saveTo(dir + L"imp.pdf", false, &e) && same());
        }
        Doc pw; CHECK(pw.open(sd + L"pw.pdf", "") == OpenResult::Password); CHECK(pw.open(sd + L"pw.pdf", "bi mat") == OpenResult::Ok);
        CHECK(pw.addNote(0, {100, 100}, L"n", 255, 0) >= 0 && pw.saveTo(dir + L"pw2.pdf", false, &e)); Doc p2; CHECK(p2.open(dir + L"pw2.pdf", "") == OpenResult::Password);
        CHECK(pw.saveTo(dir + L"pw3.pdf", true, &e)); Doc p3; CHECK(p3.open(dir + L"pw3.pdf", "") == OpenResult::Ok && p3.annots(0).size() == 1);
        Doc s; CHECK(s.open(sd + L"sample.pdf", "") == OpenResult::Ok); auto o = s.outline(); CHECK(o.size() >= 3 && o[1].depth == 1 && o[1].page == 1);
        CHECK(s.linkAt(0, {100, 505}).uri == "https://example.com/"); CHECK(s.linkAt(0, {100, 485}).page == 2);
        CHECK(s.formFieldAt(2, {120, 610}) == FPDF_FORMFIELD_TEXTFIELD);
        s.pushUndo(); s.focusPage = 2; FPDF_PAGE pg = s.page(2); FORM_OnLButtonDown(s.form, pg, 0, 120, 610); FORM_OnLButtonUp(s.form, pg, 0, 120, 610);
        for (wchar_t c : std::wstring(L"Minh")) FORM_OnChar(s.form, pg, c, 0);
        s.killFormFocus(); CHECK(s.modified() && s.saveTo(dir + L"form.pdf", false, &e)); 
        FS_POINTF fp{120, 610}; FPDF_ANNOTATION an = FPDFAnnot_GetFormFieldAtPoint(s.form, s.page(2), &fp); CHECK(an != nullptr);
        unsigned short vb[64]{}; FPDFAnnot_GetFormFieldValue(s.form, an, vb, sizeof vb); FPDFPage_CloseAnnot(an); CHECK(std::wstring((wchar_t*)vb) == L"Minh");
    }
    printf(fails ? "%d FAILED\n" : "ALL PASSED\n", fails);
    return fails;
}
