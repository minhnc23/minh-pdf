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
    CHECK(n->insertImagePage({}, img, 2, false) && n->pageCount() == 3);
    {   // Ảnh scan: nền loang từ sáng sang tối, có chữ đen và con dấu đỏ
        Pixels s; s.w = 600; s.h = 848; s.px.resize(600 * 848);
        auto ink = [](int x, int y) { return y % 40 < 4 && x > 60 && x < 540; }; auto stamp = [](int x, int y) { return x > 400 && x < 460 && y > 700 && y < 740 && (x + y) % 8 < 4; };
        for (int y = 0; y < 848; ++y) for (int x = 0; x < 600; ++x) { int b = 235 - x / 6 - y / 12; s.px[y * 600 + x] = 0xFF000000u | (stamp(x, y) ? b * 3 / 4 << 16 | b / 6 << 8 | b / 6 : ink(x, y) ? b / 5 * 0x10101u : b * 0x10101u); }
        Pixels c = s, w = s; cleanScan(c, false); cleanScan(w, true); size_t paper = 0, bad = 0, dark = 0, inks = 0, red = 0, bw = 0;
        for (int y = 0; y < 848; ++y) for (int x = 0; x < 600; ++x) { uint32_t p = c.px[y * 600 + x] & 0xFFFFFF; if (stamp(x, y)) red += (p >> 16) > (p & 255) + 80; else if (ink(x, y)) { ++inks; dark += (p & 255) < 80; bw += w.px[y * 600 + x] == 0xFF000000u; } else { ++paper; bad += (p & 255) < 245; bw += w.px[y * 600 + x] == 0xFFFFFFFFu; } }
        printf("     nền lệch %zu/%zu, chữ đậm %zu/%zu, dấu đỏ %zu\n", bad, paper, dark, inks, red);
        CHECK(bad * 100 < paper && dark * 100 > inks * 98 && red > 1000 && bw * 100 > (paper + inks) * 99); CHECK(isBilevel(w) && !isBilevel(c));
        Doc q; CHECK(q.createEmpty() && q.insertImagePage({}, w, 0, true) && std::abs(q.pageSize(0).x - 595.28) < .1 && std::abs(q.pageSize(0).y - 841.89) < .1);
        std::wstring er; CHECK(q.saveTo(dir + L"bw.pdf", false, &er)); GetFileAttributesExW((dir + L"bw.pdf").c_str(), GetFileExInfoStandard, &fa); printf("     bw size=%lu\n", fa.nFileSizeLow); CHECK(fa.nFileSizeLow < 20000);
        Pixels r2; q.render(0, 595, 842, 0, 0, 595, 842, 0, PageColors::Normal, false, false, r2); CHECK((r2.px[300 * 595 + 30] & 255) > 240 && (r2.px[(int)(842 * 402. / 848) * 595 + 300] & 255) < 100);
        CHECK(!q.insertImagePage(Bytes{1, 2, 3}, w, 1, true) && q.pageCount() == 1);
    }
    {   // Lớp chữ nhận dạng: vô hình, tìm được, đúng vị trí, kể cả trang xoay
        for (int rot : {0, 1}) {
            Pixels s; s.w = 600; s.h = 848; s.px.assign(600 * 848, 0xFFFFFFFFu); for (int y = 100; y < 120; ++y) for (int x = 60; x < 300; ++x) s.px[y * 600 + x] = 0xFF202020u;
            auto q = std::make_shared<Doc>(); CHECK(q->createEmpty() && q->insertImagePage({}, s, 0, true)); if (rot) q->rotatePages({0}, 1); CHECK(q->pageText(0).empty());
            PtD z = q->pageSize(0); int W0 = (int)z.x, H0 = (int)z.y; Pixels a, b; q->render(0, W0, H0, 0, 0, W0, H0, 0, PageColors::Normal, false, false, a);
            CHECK(q->addTextLayer({{0, {{{.1, .2, .5, .23}, .224, .226, {{.1, .28, L"Nguyễn"}, {.3, .5, L"đường"}}}, {{.1, .3, .4, .33}, .325, .325, {{.1, .4, L"second"}}}}}}));
            std::wstring er; CHECK(q->saveTo(dir + L"ocr.pdf", false, &er)); auto r3 = std::make_shared<Doc>(); CHECK(r3->open(dir + L"ocr.pdf", "") == OpenResult::Ok);
            r3->render(0, W0, H0, 0, 0, W0, H0, 0, PageColors::Normal, false, false, b); CHECK(a.px == b.px);
            std::wstring t = r3->pageText(0); size_t k = t.find(L"Nguyễn đường"); CHECK(k != std::wstring::npos && t.find(L"second") > k);
            auto hs = r3->search(0, L"duong", SearchOpts{}); CHECK(hs.size() == 1);
            if (hs.size() == 1) { auto rc = r3->rangeRects(0, hs[0].start, hs[0].count); Affine iv = r3->unitToPage(0, 0).inverse(); CHECK(!rc.empty()); PtD u = iv.map(rc[0].l, rc[0].t), v = iv.map(rc[0].r, rc[0].b); double x0 = std::min(u.x, v.x), x1 = std::max(u.x, v.x), y0 = std::min(u.y, v.y), y1 = std::max(u.y, v.y); printf("     rot%d %.3f..%.3f, %.3f..%.3f\n", rot, x0, x1, y0, y1); CHECK(std::abs(x0 - .3) < .02 && std::abs(x1 - .5) < .02 && y0 > .18 && y1 < .25); }
            CHECK(q->undo() && q->pageText(0).empty());
        }
    }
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
