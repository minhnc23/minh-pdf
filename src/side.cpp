// Thanh bên: ảnh thu nhỏ, mục lục, bình luận, tìm kiếm.
#include "app.h"
#include <windowsx.h>
#include <gdiplus.h>
#include <algorithm>
#include <cmath>

int g_sidePanel = 0, g_sideWidth = 230;  // đơn vị 96 dpi
static HWND hFind;
static int hot = -1, hotStrip = -1, hotOpt = -1;
static int token = 0;
static bool sizing = false, dragging = false, thumbDown = false;
static POINT down;
static int dropAt = -1;
static SearchOpts opts;
static UINT_PTR kTimerFind = 5;

static int strip() { return S(42); }
static int head() { return g_sidePanel == 3 ? S(112) : S(38); }
static RECT listRect() { RECT r; GetClientRect(hSide, &r); r.left = strip(); r.top = head(); r.right -= S(4); return r; }

// ---- mục lục: chỉ số các dòng đang hiện
static std::vector<int> outlineRows(Tab& t) {
    std::vector<int> v;
    int hide = 1 << 30;
    for (int i = 0; i < (int)t.outline.size(); ++i) {
        auto& o = t.outline[i];
        if (o.depth > hide) continue;
        hide = 1 << 30;
        v.push_back(i);
        if (!o.open) hide = o.depth;
    }
    return v;
}
static bool hasKids(Tab& t, int i) { return i + 1 < (int)t.outline.size() && t.outline[i + 1].depth > t.outline[i].depth; }

struct Grid { int cols, cw, ch, tw, th; };
static Grid grid() {
    RECT r = listRect();
    int w = r.right - r.left;
    Grid g;
    g.cols = std::max(1, w / S(150));
    g.cw = w / g.cols;
    g.tw = std::min(g.cw - S(28), S(200));
    g.th = (int)(g.tw * 1.414);
    g.ch = g.th + S(34);
    return g;
}
static int rowH() { return g_sidePanel == 1 ? S(28) : g_sidePanel == 2 ? S(58) : S(44); }
static int contentH() {
    Tab* t = tab();
    if (!t) return 0;
    switch (g_sidePanel) {
    case 0: { Grid g = grid(); return (t->doc->pageCount() + g.cols - 1) / g.cols * g.ch + S(8); }
    case 1: return (int)outlineRows(*t).size() * rowH();
    case 2: return (int)t->notes.size() * rowH();
    case 3: return (int)t->hits.size() * rowH();
    }
    return 0;
}
static double& scroll() { static double none; Tab* t = tab(); return t && g_sidePanel >= 0 && g_sidePanel < 4 ? t->sideScroll[g_sidePanel] : (none = 0); }
static void setScroll(double y) {
    RECT r = listRect();
    int h = contentH(), v = std::max(1L, r.bottom - r.top);
    scroll() = std::clamp(y, 0.0, (double)std::max(0, h - v));
    SCROLLINFO s{sizeof s, SIF_ALL};
    s.nMax = std::max(0, h - 1);
    s.nPage = v;
    s.nPos = (int)scroll();
    SetScrollInfo(hSide, SB_VERT, &s, TRUE);
    InvalidateRect(hSide, nullptr, FALSE);
}
void sideRefresh() { setScroll(scroll()); }  // thanh bên đang thu gọn thì nội dung cao 0, thanh cuộn tự ẩn
static void ensure(int y, int h) {
    RECT r = listRect();
    int v = r.bottom - r.top;
    if (y < scroll()) setScroll(y - S(6));
    else if (y + h > scroll() + v) setScroll(y + h - v + S(6));
    else sideRefresh();
}
void sideCurPage() {
    Tab* t = tab();
    if (!t || g_sidePanel != 0) { InvalidateRect(hSide, nullptr, FALSE); return; }
    Grid g = grid();
    ensure(t->cur / g.cols * g.ch, g.ch);
}

static void loadPanel() {
    Tab* t = tab();
    if (!t) return;
    if (g_sidePanel == 1 && !t->outlineLoaded) { t->outline = t->doc->outline(); t->outlineLoaded = true; }
    if (g_sidePanel == 2 && t->notesStructure != t->doc->structure) {
        t->notes.clear();
        t->notesStructure = t->doc->structure;
        t->notesToken = ++token;
        rendererScan({ScanJob::Comments, t->doc, t->notesToken, 0, t->doc->pageCount(), t->doc->structure, L"", {}});
    }
}
void sidePageEdited(int pg) {
    Tab* t = tab();
    if (!t || t->notesStructure < 0) return;
    std::erase_if(t->notes, [&](const AnnotInfo& a) { return a.page == pg; });
    auto v = t->doc->annots(pg);
    auto it = std::lower_bound(t->notes.begin(), t->notes.end(), pg, [](const AnnotInfo& a, int p) { return a.page < p; });
    t->notes.insert(it, v.begin(), v.end());
    sideRefresh();
}
void sideStartSearch() {
    Tab* t = tab();
    if (!t) return;
    wchar_t b[512];
    GetWindowTextW(hFind, b, 512);
    t->needle = b;
    t->hits.clear();
    t->hit = -1;
    t->searched = 0;
    t->searchToken = ++token;
    t->searching = !t->needle.empty() && t->doc->pageCount();
    rendererCancelScan(ScanJob::Search, t->doc.get());
    if (t->searching) rendererScan({ScanJob::Search, t->doc, t->searchToken, t->cur, t->doc->pageCount(), t->doc->structure, t->needle, opts});
    setScroll(0);
    viewInvalidate();
}
void sideScanDone(ScanDone* p) {
    std::unique_ptr<ScanDone> d(p);
    for (size_t i = 0; i < tabs.size(); ++i) {
        Tab& t = *tabs[i];
        bool cur = (int)i == curTab;
        if (d->kind == ScanJob::Search && d->token == t.searchToken && t.searching) {
            ++t.searched;
            if (d->last) t.searching = false;
            if (!d->hits.empty() && t.hits.size() < 20000) {
                // Quét bắt đầu từ trang hiện tại nên phải chèn đúng thứ tự trang.
                bool first = t.hits.empty();
                auto it = std::lower_bound(t.hits.begin(), t.hits.end(), d->page, [](const Hit& h, int q) { return h.page < q; });
                int at = (int)(it - t.hits.begin());
                t.hits.insert(it, d->hits.begin(), d->hits.end());
                if (first) t.hit = 0;
                else if (at <= t.hit) t.hit += (int)d->hits.size();
                if (cur && first) viewShowHit();
                if (cur) viewInvalidate();
            }
            if (cur && g_sidePanel == 3 && (!d->hits.empty() || d->last || t.searched % 16 == 0)) sideRefresh();
        }
        if (d->kind == ScanJob::Comments && d->token == t.notesToken && !d->annots.empty()) {
            std::erase_if(t.notes, [&](const AnnotInfo& a) { return a.page == d->page; });
            auto it = std::lower_bound(t.notes.begin(), t.notes.end(), d->page, [](const AnnotInfo& a, int q) { return a.page < q; });
            t.notes.insert(it, d->annots.begin(), d->annots.end());
            if (cur && g_sidePanel == 2) sideRefresh();
        }
    }
}
static void showHit(int i) {
    Tab* t = tab();
    t->hit = i;
    viewShowHit();
    if (g_sidePanel == 3) ensure(i * rowH(), rowH());
}
void sideNextHit(int dir) {
    Tab* t = tab();
    if (!t) return;
    wchar_t b[512];
    GetWindowTextW(hFind, b, 512);
    if (t->needle != b) { sideStartSearch(); return; }
    if (t->hits.empty()) { if (t->needle.empty()) sideFocusFind(); return; }
    int n = (int)t->hits.size();
    showHit(((t->hit + dir) % n + n) % n);
}
void sideFocusFind() {
    if (g_sidePanel != 3) sideShow(3);
    std::wstring s = viewSelText();
    if (!s.empty() && s.size() < 80 && s.find(L'\r') == std::wstring::npos) SetWindowTextW(hFind, s.c_str());
    SetFocus(hFind);
    SendMessageW(hFind, EM_SETSEL, 0, -1);
}
void sideShow(int p) {
    g_sidePanel = p;
    regSet(L"SidePanel", p);
    if (p != 0) viewSetThumbs({});
    if (p >= 0) loadPanel();
    layoutMain();
    sideLayout();
    if (p == 0) sideCurPage(); else sideRefresh();
    updateUi();
}
void sideDocChanged() {
    Tab* t = tab();
    if (t && t->thumbSel.size() && *t->thumbSel.rbegin() >= t->doc->pageCount()) t->thumbSel.clear();
    if (t) { std::wstring n = t->needle; wchar_t b[512]; GetWindowTextW(hFind, b, 512); if (n != b) SetWindowTextW(hFind, n.c_str()); KillTimer(hSide, kTimerFind); }
    loadPanel();
    sideRefresh();
}
void sideLayout() {
    RECT r;
    GetClientRect(hSide, &r);
    MoveWindow(hFind, strip() + S(38), S(45), std::max(10L, r.right - strip() - S(56)), S(19), TRUE);
    MoveWindow(hAsk, strip(), 0, std::max(10L, r.right - strip()), r.bottom, TRUE);
    ShowWindow(hAsk, g_sidePanel == 4 ? SW_SHOW : SW_HIDE);
    ShowWindow(hFind, g_sidePanel == 3 ? SW_SHOW : SW_HIDE);
    SendMessageW(hFind, WM_SETFONT, (WPARAM)font(F_UI), TRUE);
}

// ---------------------------------------------------------------- vẽ

static const struct { int ic; const wchar_t *vi, *en; } kPanels[] = {
    {IC_files, L"Trang", L"Pages"}, {IC_list_tree, L"Mục lục (bookmark)", L"Bookmarks"}, {IC_messages_square, L"Bình luận", L"Comments"}, {IC_search, L"Tìm kiếm", L"Search"}, {IC_bot, L"Trợ lý (Claude Code)", L"Assistant (Claude Code)"}};
static const int kCount = 5;  // mục cuối là cửa sổ trợ lý riêng
static const wchar_t* annotName(const AnnotInfo& a) {
    if (a.kind == "line") return T(L"Đường thẳng", L"Line");
    if (a.kind == "arrow") return T(L"Mũi tên", L"Arrow");
    if (a.kind == "text") return T(L"Chữ", L"Text");
    if (a.kind == "image") return T(L"Ảnh / chữ ký", L"Image / signature");
    switch (a.subtype) {
    case FPDF_ANNOT_TEXT: return T(L"Ghi chú", L"Note");
    case FPDF_ANNOT_HIGHLIGHT: return T(L"Tô sáng", L"Highlight");
    case FPDF_ANNOT_UNDERLINE: return T(L"Gạch chân", L"Underline");
    case FPDF_ANNOT_STRIKEOUT: return T(L"Gạch ngang", L"Strikethrough");
    case FPDF_ANNOT_SQUIGGLY: return T(L"Gạch sóng", L"Squiggly");
    case FPDF_ANNOT_INK: return T(L"Nét vẽ", L"Drawing");
    case FPDF_ANNOT_SQUARE: return T(L"Hình chữ nhật", L"Rectangle");
    case FPDF_ANNOT_CIRCLE: return T(L"Hình elip", L"Ellipse");
    case FPDF_ANNOT_FREETEXT: return T(L"Chữ", L"Text");
    case FPDF_ANNOT_STAMP: return T(L"Con dấu", L"Stamp");
    }
    return T(L"Chú thích", L"Annotation");
}
static std::wstring dateText(const std::wstring& d) {
    if (d.size() < 10 || d.compare(0, 2, L"D:")) return {};
    return d.substr(8, 2) + L"/" + d.substr(6, 2) + L"/" + d.substr(2, 4);
}
static RECT makeBtn() { RECT L = listRect(); return {L.left + S(14), L.top + S(38), std::min<LONG>(L.right - S(8), L.left + S(174)), L.top + S(68)}; }
static std::wstring oneLine(std::wstring s) { for (auto& c : s) if (c < 32) c = L' '; return s; }

static void paint() {
    BackBuffer b(hSide);
    HDC dc = b.dc;
    fill(dc, b.rc, th.bar);
    RECT st{0, 0, strip(), b.rc.bottom};
    fill(dc, st, th.bg);
    for (int i = 0; i < kCount; ++i) {
        RECT r{S(4), S(6) + i * S(40), strip() - S(4), S(6) + i * S(40) + S(34)};
        if (i == g_sidePanel || i == hotStrip) roundRect(dc, r, S(6), i == g_sidePanel ? th.active : th.hover);
        icon(dc, kPanels[i].ic, r.left + (r.right - r.left - S(20)) / 2, r.top + S(7), S(20), i == g_sidePanel ? th.accent : th.dim);
    }
    fill(dc, {b.rc.right - 1, 0, b.rc.right, b.rc.bottom}, th.line);
    if (g_sidePanel < 0 || g_sidePanel == 4) return;
    Tab* t = tab();
    RECT L = listRect();
    int x = L.left, w = L.right - L.left, y0 = L.top - (int)scroll(), rh = rowH();
    HRGN clip = CreateRectRgn(L.left, L.top, L.right, L.bottom);
    SelectClipRgn(dc, clip);
    auto empty = [&](const std::wstring& s) { RECT r{x + S(16), L.top + S(18), L.right - S(12), L.bottom}; text(dc, s, r, th.dim, F_UI, DT_LEFT | DT_WORDBREAK | DT_NOPREFIX); };
    std::vector<TileReq> want;
    if (!t) empty(T(L"Chưa mở tài liệu nào.", L"No document is open."));
    else if (g_sidePanel == 0) {
        Grid g = grid();
        for (int i = std::max(0, (int)scroll() / g.ch) * g.cols; i < t->doc->pageCount(); ++i) {
            int cx = x + i % g.cols * g.cw, cy = y0 + S(8) + i / g.cols * g.ch;
            if (cy > L.bottom) break;
            PtD s = t->doc->pageSize(i);
            double k = std::min(g.tw / s.x, g.th / s.y);
            int pw = std::max(1, (int)(s.x * k)), ph = std::max(1, (int)(s.y * k)), px = cx + (g.cw - pw) / 2, py = cy + (g.th - ph) / 2;
            bool sel = t->thumbSel.count(i), cur = i == t->cur;
            if (sel || i == hot) roundRect(dc, {cx + S(4), cy - S(5), cx + g.cw - S(4), cy + g.ch - S(9)}, S(6), sel ? th.active : th.hover);
            fill(dc, {px - 1, py - 1, px + pw + 1, py + ph + 1}, cur ? th.accent : th.line);
            if (cur) fill(dc, {px - S(2), py - S(2), px + pw + S(2), py + ph + S(2)}, th.accent);
            fill(dc, {px, py, px + pw, py + ph}, nightTone() ? RGB(30, 30, 30) : RGB(255, 255, 255));
            if (auto* im = viewThumb(t, i, pw, ph, want)) {
                BITMAPINFO bi{};
                bi.bmiHeader = {sizeof(BITMAPINFOHEADER), im->w, -im->h, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
                StretchDIBits(dc, px, py, pw, ph, 0, 0, im->w, im->h, im->px.data(), &bi, DIB_RGB_COLORS, SRCCOPY);
            }
            text(dc, std::to_wstring(i + 1), {cx, cy + g.th + S(4), cx + g.cw, cy + g.th + S(22)}, cur ? th.accent : th.dim, cur ? F_BOLD : F_SMALL, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
        if (dragging && dropAt >= 0) {
            int c = dropAt % g.cols, r = dropAt / g.cols;
            if (g.cols == 1) fill(dc, {x + S(10), y0 + r * g.ch + S(1), L.right - S(10), y0 + r * g.ch + S(4)}, th.accent);
            else fill(dc, {x + c * g.cw - S(1), y0 + S(8) + r * g.ch, x + c * g.cw + S(2), y0 + S(8) + r * g.ch + g.th}, th.accent);
        }
    } else if (g_sidePanel == 1) {
        auto rows = outlineRows(*t);
        if (rows.empty()) {
            text(dc, T(L"Chưa có bookmark.", L"No bookmarks yet."), {x + S(14), L.top + S(8), L.right - S(8), L.top + S(28)}, th.dim);
            RECT r = makeBtn();
            roundRect(dc, r, S(6), th.accent);
            text(dc, T(L"Tạo từ nội dung", L"Create from content"), r, th.accentText, F_BOLD, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
        int cur = -1;
        for (int i : rows) if (t->outline[i].page >= 0 && t->outline[i].page <= t->cur) cur = i;
        for (int n = std::max(0, (int)scroll() / rh); n < (int)rows.size(); ++n) {
            int y = y0 + n * rh, i = rows[n];
            if (y > L.bottom) break;
            auto& o = t->outline[i];
            if (n == hot || i == cur) roundRect(dc, {x + S(4), y + S(1), L.right - S(4), y + rh - S(1)}, S(5), i == cur ? th.active : th.hover);
            int ix = x + S(8) + std::min(o.depth, 8) * S(14);
            if (hasKids(*t, i)) icon(dc, o.open ? IC_chevron_down : IC_chevron_right, ix, y + S(7), S(14), th.dim);
            text(dc, oneLine(o.title), {ix + S(20), y, L.right - S(10), y + rh}, i == cur ? th.accent : th.text);
        }
    } else if (g_sidePanel == 2) {
        if (t->notes.empty()) empty(T(L"Chưa có chú thích nào. Chọn công cụ ở thẻ Chú thích để bắt đầu.", L"No annotations yet. Pick a tool on the Comment tab to start."));
        for (int n = std::max(0, (int)scroll() / rh); n < (int)t->notes.size(); ++n) {
            int y = y0 + n * rh;
            if (y > L.bottom) break;
            auto& a = t->notes[n];
            bool sel = t->ann.index == a.index && t->ann.page == a.page;
            if (n == hot || sel) roundRect(dc, {x + S(4), y + S(1), L.right - S(4), y + rh - S(1)}, S(5), sel ? th.active : th.hover);
            roundRect(dc, {x + S(12), y + S(12), x + S(22), y + S(22)}, S(3), a.color == CLR_INVALID ? th.dim : a.color);
            std::wstring pg = std::to_wstring(a.page + 1);
            int pwid = textWidth(pg, F_SMALL) + S(4);
            text(dc, annotName(a), {x + S(30), y + S(7), L.right - S(12) - pwid, y + S(27)}, th.text, F_BOLD);
            text(dc, pg, {L.right - S(10) - pwid, y + S(7), L.right - S(10), y + S(27)}, th.dim, F_SMALL, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
            std::wstring s = a.text.empty() ? a.author + (a.author.empty() ? L"" : L"  ") + dateText(a.date) : oneLine(a.text);
            text(dc, s, {x + S(30), y + S(28), L.right - S(10), y + S(50)}, th.dim);
        }
    } else {
        if (t->hits.empty() && !t->searching && !t->needle.empty()) empty(T(L"Không tìm thấy kết quả nào.", L"No matches found."));
        for (int n = std::max(0, (int)scroll() / rh); n < (int)t->hits.size(); ++n) {
            int y = y0 + n * rh;
            if (y > L.bottom) break;
            auto& h = t->hits[n];
            if (n == hot || n == t->hit) roundRect(dc, {x + S(4), y + S(1), L.right - S(4), y + rh - S(1)}, S(5), n == t->hit ? th.active : th.hover);
            text(dc, T(L"Trang ", L"Page ") + std::to_wstring(h.page + 1), {x + S(14), y + S(4), L.right - S(8), y + S(20)}, th.dim, F_SMALL);
            // Từ khớp in đậm; cắt bớt phần trước để luôn thấy được từ khớp.
            std::wstring pre = h.before;
            int room = w - S(26), mw = std::min(textWidth(h.match, F_BOLD), room);
            while (!pre.empty() && textWidth(pre, F_UI) + mw > room * 2 / 3) pre.erase(0, std::max<size_t>(1, pre.size() / 6));
            int px = x + S(14), pwid = textWidth(pre, F_UI);
            if (!pre.empty() && pre.back() == L' ') pwid = std::max(pwid, textWidth(pre + L".", F_UI) - textWidth(L".", F_UI));
            text(dc, pre, {px, y + S(20), px + pwid + 2, y + S(40)}, th.text, F_UI, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            text(dc, h.match, {px + pwid, y + S(20), L.right - S(10), y + S(40)}, th.accent, F_BOLD);
            text(dc, h.after, {px + pwid + mw, y + S(20), L.right - S(10), y + S(40)}, th.text);
        }
    }
    (void)w;
    SelectClipRgn(dc, nullptr);
    DeleteObject(clip);
    if (g_sidePanel == 0) viewSetThumbs(std::move(want));
    // Đầu mục
    std::wstring hd = T(kPanels[g_sidePanel].vi, kPanels[g_sidePanel].en);
    if (t && g_sidePanel == 2 && !t->notes.empty()) hd += L" (" + std::to_wstring(t->notes.size()) + L")";
    if (t && g_sidePanel == 0 && t->thumbSel.size() > 1) hd = std::to_wstring(t->thumbSel.size()) + T(L" trang được chọn", L" pages selected");
    text(dc, hd, {x + S(14), 0, L.right, S(38)}, th.text, F_BOLD);
    if (g_sidePanel == 3) {
        roundRect(dc, {x + S(10), S(38), L.right - S(8), S(70)}, S(6), th.field, 255, GetFocus() == hFind ? th.accent : th.line);
        icon(dc, IC_search, x + S(17), S(46), S(16), th.dim);
        const wchar_t* names[] = {T(L"Đúng dấu", L"Accents"), L"Aa", T(L"Cả từ", L"Word")};
        bool on[] = {!opts.ignoreMarks, opts.matchCase, opts.wholeWord};
        int cx = x + S(10);
        for (int i = 0; i < 3; ++i) {
            int cw = textWidth(names[i], F_SMALL) + S(14);
            roundRect(dc, {cx, S(76), cx + cw, S(98)}, S(5), on[i] ? th.active : hotOpt == i ? th.hover : th.bar, 255, on[i] ? th.accent : th.line);
            text(dc, names[i], {cx, S(76), cx + cw, S(98)}, on[i] ? th.accent : th.dim, F_SMALL, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            cx += cw + S(5);
        }
        if (t && (t->searching || !t->hits.empty())) {
            std::wstring c = t->hits.empty() ? std::to_wstring(t->searched * 100 / std::max(1, t->doc->pageCount())) + L"%" : std::to_wstring(t->hit + 1) + L"/" + std::to_wstring(t->hits.size()) + (t->searching ? L"…" : L"");
            text(dc, c, {x + S(90), 0, L.right - S(8), S(38)}, th.dim, F_SMALL, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        }
    }
}

// ---------------------------------------------------------------- tương tác

static int optAt(int x, int y) {
    if (g_sidePanel != 3 || y < S(76) || y >= S(98)) return -1;
    const wchar_t* names[] = {T(L"Đúng dấu", L"Accents"), L"Aa", T(L"Cả từ", L"Word")};
    int cx = strip() + S(10);
    for (int i = 0; i < 3; ++i) {
        int cw = textWidth(names[i], F_SMALL) + S(14);
        if (x >= cx && x < cx + cw) return i;
        cx += cw + S(5);
    }
    return -1;
}
static int rowAt(int x, int y) {
    Tab* t = tab();
    RECT L = listRect();
    if (!t || g_sidePanel < 0 || g_sidePanel == 4 || x < L.left || x >= L.right || y < L.top) return -1;
    int yy = y - L.top + (int)scroll();
    if (g_sidePanel == 0) {
        Grid g = grid();
        int c = std::min((x - (int)L.left) / g.cw, g.cols - 1), i = std::max(0, yy - S(3)) / g.ch * g.cols + c;
        return i < t->doc->pageCount() ? i : -1;
    }
    int n = g_sidePanel == 1 ? (int)outlineRows(*t).size() : g_sidePanel == 2 ? (int)t->notes.size() : (int)t->hits.size(), i = yy / rowH();
    return i < n ? i : -1;
}
static void click(int x, int y) {
    Tab* t = tab();
    if (x < strip()) {
        int i = (y - S(6)) / S(40);
        if (y >= S(6) && i < kCount) { sideShow(i == g_sidePanel ? -1 : i); if (i == 3 && g_sidePanel == 3) SetFocus(hFind); if (g_sidePanel == 4) askFocus(); }
        return;
    }
    if (int o = optAt(x, y); o >= 0) {
        if (o == 0) opts.ignoreMarks = !opts.ignoreMarks; else if (o == 1) opts.matchCase = !opts.matchCase; else opts.wholeWord = !opts.wholeWord;
        sideStartSearch();
        return;
    }
    int i = rowAt(x, y);
    if (!t) return;
    if (g_sidePanel == 0) {
        bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0;
        if (i < 0) t->thumbSel.clear();
        else if (shift) { t->thumbSel.clear(); for (int k = std::min(i, t->thumbAnchor); k <= std::max(i, t->thumbAnchor); ++k) t->thumbSel.insert(k); }
        else if (ctrl) { if (!t->thumbSel.erase(i)) t->thumbSel.insert(i); t->thumbAnchor = i; }
        else {
            if (!t->thumbSel.count(i)) t->thumbSel = {i};
            t->thumbAnchor = i;
            viewGoto(i);
        }
        thumbDown = i >= 0;
        down = {x, y};
        SetCapture(hSide);
        SetFocus(hSide);
        sideRefresh();
        return;
    }
    if (g_sidePanel == 1 && t->outline.empty()) { RECT r = makeBtn(); if (PtInRect(&r, {x, y})) cmd(C_OUTLINE); return; }
    if (i < 0) return;
    if (g_sidePanel == 1) {
        int k = outlineRows(*t)[i];
        auto& o = t->outline[k];
        int ix = strip() + S(8) + std::min(o.depth, 8) * S(14);
        if (hasKids(*t, k) && x < ix + S(18)) { o.open = !o.open; sideRefresh(); return; }
        if (o.page < 0 && !o.uri.empty()) openUri(o.uri);
        if (o.page >= 0) {
            double v = 0;
            if (o.y >= 0) { PtD u = t->doc->unitToPage(o.page, t->rot).inverse().map(0, o.y); if (t->rot == 0) v = std::clamp(u.y, 0.0, 1.0); }
            viewGoto(o.page, v, true);
        }
    } else if (g_sidePanel == 2) {
        AnnotInfo a = t->notes[i];
        PtD u = t->doc->unitToPage(a.page, t->rot).inverse().map(a.rect.l, a.rect.t);
        viewGoto(a.page, std::max(1e-6, u.y));
        viewSelectAnnot(a);
        sideRefresh();
    } else showHit(i);
}
static void context(int x, int y) {
    Tab* t = tab();
    int i = rowAt(x, y);
    POINT p{x, y};
    ClientToScreen(hSide, &p);
    if (t && g_sidePanel == 1 && x >= strip()) {
        auto rows = outlineRows(*t);
        int k = i >= 0 ? rows[i] : -1;
        std::vector<MenuItem> m;
        if (k >= 0) m = {{C_RENBM, T(L"Đổi tên…", L"Rename…")}, {C_DELBM, hasKids(*t, k) ? T(L"Xoá, gồm cả mục con", L"Delete with sub-items") : T(L"Xoá", L"Delete")}, {0, L""}};
        m.push_back({C_ADDBM, T(L"Thêm bookmark cho trang đang xem…\tCtrl+Shift+B", L"Add bookmark for current page…\tCtrl+Shift+B")});
        m.push_back({C_OUTLINE, t->outline.empty() ? T(L"Tạo từ nội dung…", L"Create from content…") : T(L"Sửa cả danh sách…", L"Edit the whole list…")});
        int c = popup(m, p);
        if (c == C_RENBM) bookmarkRename(k); else if (c == C_DELBM) bookmarkDelete(k); else if (c) cmd(c);
        return;
    }
    if (!t || i < 0) return;
    if (g_sidePanel == 0) {
        if (!t->thumbSel.count(i)) t->thumbSel = {i};
        t->thumbAnchor = i;
        sideRefresh();
        int c = popup({{C_ROTL, T(L"Xoay trái", L"Rotate left")}, {C_ROTR, T(L"Xoay phải", L"Rotate right")}, {C_ROTPAGES, T(L"Xoay trang…", L"Rotate pages…")}, {0, L""}, {C_INSBLANK, T(L"Chèn trang trắng", L"Insert blank page")},
                       {C_INSFILE, T(L"Chèn trang từ file…", L"Insert from file…")}, {C_EXTRACT, T(L"Trích trang ra file mới…", L"Extract to new file…")}, {C_SPLIT, T(L"Tách ra file, chọn tên và nơi lưu…", L"Split to a file…")}, {0, L""}, {C_ADDBM, T(L"Thêm bookmark cho trang này…", L"Add bookmark for this page…")}, {0, L""},
                       {C_DELPAGES, T(L"Xoá trang", L"Delete pages"), false, (int)t->thumbSel.size() < t->doc->pageCount()}}, p);
        if (c == C_ADDBM) bookmarkAdd(i, -1, L""); else if (c) cmd(c);
    } else if (g_sidePanel == 2) {
        viewSelectAnnot(t->notes[i]);
        sideRefresh();
        int c = popup({{C_EDITANNOT, T(L"Sửa nội dung…", L"Edit text…")}, {C_DELETE, T(L"Xoá chú thích", L"Delete annotation")}}, p);
        if (c == C_EDITANNOT) { viewGoto(t->notes[i].page); }
        if (c) cmd(c);
    }
}
static LRESULT CALLBACK findProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    if (m == WM_KEYDOWN && w == VK_RETURN) { KillTimer(hSide, kTimerFind); sideNextHit(GetKeyState(VK_SHIFT) < 0 ? -1 : 1); return 0; }
    if (m == WM_KEYDOWN && w == VK_ESCAPE) { SetFocus(hView); return 0; }
    if (m == WM_KEYDOWN && w == 'A' && GetKeyState(VK_CONTROL) < 0) { SendMessageW(h, EM_SETSEL, 0, -1); return 0; }
    if (m == WM_CHAR && (w == 13 || w == 27 || w == 1)) return 0;
    if (m == WM_SETFOCUS || m == WM_KILLFOCUS) InvalidateRect(hSide, nullptr, FALSE);
    return DefSubclassProc(h, m, w, l);
}
static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    int x = GET_X_LPARAM(l), y = GET_Y_LPARAM(l);
    static HBRUSH br = nullptr;
    switch (m) {
    case WM_CREATE:
        hFind = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | ES_AUTOHSCROLL, 0, 0, 10, 10, h, (HMENU)1, g_inst, nullptr);
        SendMessageW(hFind, EM_SETCUEBANNER, TRUE, (LPARAM)T(L"Tìm trong tài liệu", L"Find in document"));
        SetWindowSubclass(hFind, findProc, 1, 0);
        askCreate(h);
        return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: paint(); return 0;
    case WM_SIZE: if (hSide) { sideLayout(); sideRefresh(); } return 0;
    case WM_CTLCOLOREDIT:
        if (br) DeleteObject(br);
        br = CreateSolidBrush(th.field);
        SetTextColor((HDC)w, th.text);
        SetBkColor((HDC)w, th.field);
        return (LRESULT)br;
    case WM_COMMAND: if (HIWORD(w) == EN_CHANGE) SetTimer(h, kTimerFind, 250, nullptr); return 0;
    case WM_TIMER: if (w == kTimerFind) { KillTimer(h, w); Tab* t = tab(); wchar_t b[512]; GetWindowTextW(hFind, b, 512); if (t && t->needle != b) sideStartSearch(); } return 0;
    case WM_LBUTTONDOWN: {
        RECT r;
        GetClientRect(h, &r);
        if (g_sidePanel >= 0 && x >= r.right - S(5)) { sizing = true; SetCapture(h); return 0; }
        click(x, y);
        return 0;
    }
    case WM_LBUTTONDBLCLK: if (g_sidePanel == 2 && rowAt(x, y) >= 0) { click(x, y); cmd(C_EDITANNOT); } else click(x, y); return 0;
    case WM_MOUSEMOVE: {
        if (sizing) {
            POINT p{x, y};
            MapWindowPoints(h, hMain, &p, 1);
            g_sideWidth = std::clamp((int)(p.x * 96 / g_dpi), 170, 600);
            layoutMain();
            return 0;
        }
        if (thumbDown && (dragging || std::abs(x - down.x) + std::abs(y - down.y) > S(8))) {
            dragging = true;
            Tab* t = tab();
            RECT L = listRect();
            Grid g = grid();
            if (y < L.top + S(20)) setScroll(scroll() - S(16)); else if (y > L.bottom - S(20)) setScroll(scroll() + S(16));
            int yy = y - L.top + (int)scroll(), c = std::clamp((int)std::lround((x - L.left) / (double)g.cw), 0, g.cols);
            int at = g.cols == 1 ? (int)std::lround(yy / (double)g.ch) : std::max(0, yy) / g.ch * g.cols + c;
            dropAt = std::clamp(at, 0, t ? t->doc->pageCount() : 0);
            SetCursor(LoadCursor(nullptr, IDC_SIZEALL));
            InvalidateRect(h, nullptr, FALSE);
            return 0;
        }
        TRACKMOUSEEVENT tm{sizeof tm, TME_LEAVE, h, 0};
        TrackMouseEvent(&tm);
        RECT r;
        GetClientRect(h, &r);
        int s = x < strip() && y >= S(6) && (y - S(6)) / S(40) < kCount ? (y - S(6)) / S(40) : -1, i = rowAt(x, y), o = optAt(x, y);
        SetCursor(LoadCursor(nullptr, g_sidePanel >= 0 && x >= r.right - S(5) ? IDC_SIZEWE : IDC_ARROW));
        if (s != hotStrip || i != hot || o != hotOpt) { hotStrip = s; hot = i; hotOpt = o; InvalidateRect(h, nullptr, FALSE); }
        std::wstring tt = s >= 0 ? T(kPanels[s].vi, kPanels[s].en) : L"";
        if (o == 0) tt = T(L"Phân biệt có dấu và không dấu", L"Match accents");
        if (o == 1) tt = T(L"Phân biệt chữ hoa và chữ thường", L"Match case");
        if (o == 2) tt = T(L"Chỉ tìm cả từ", L"Whole words only");
        Tab* t = tab();
        if (t && i >= 0 && g_sidePanel == 1) { tt = t->outline[outlineRows(*t)[i]].title; if (textWidth(tt, F_UI) < listRect().right - strip() - S(40)) tt.clear(); }
        if (t && i >= 0 && g_sidePanel == 2) tt = t->notes[i].text.substr(0, 400);
        tip(h, tt);
        return 0;
    }
    case WM_LBUTTONUP: {
        bool d = dragging, td = thumbDown;
        dragging = thumbDown = false;
        if (sizing) { sizing = false; regSet(L"SideWidth", g_sideWidth); }
        if (GetCapture() == h) ReleaseCapture();
        Tab* t = tab();
        if (d && t && dropAt >= 0) {
            std::vector<int> v(t->thumbSel.begin(), t->thumbSel.end());
            int before = (int)std::count_if(v.begin(), v.end(), [&](int i) { return i < dropAt; }), at = dropAt - before;
            if (t->doc->movePages(v, dropAt)) {
                t->thumbSel.clear();
                for (size_t i = 0; i < v.size(); ++i) t->thumbSel.insert(at + (int)i);
                t->cur = at;
                t->outlineLoaded = false;
                sideDocChanged();
                viewLayout(false);
                viewGoto(at);
            }
        } else if (td && t && GetKeyState(VK_CONTROL) >= 0 && GetKeyState(VK_SHIFT) >= 0) t->thumbSel = {t->thumbAnchor};
        dropAt = -1;
        sideRefresh();
        return 0;
    }
    case WM_MOUSELEAVE: hot = hotStrip = hotOpt = -1; InvalidateRect(h, nullptr, FALSE); return 0;
    case WM_SETCURSOR: if (LOWORD(l) == HTCLIENT && (HWND)w == h) return TRUE; break;
    case WM_RBUTTONUP: context(x, y); return 0;
    case WM_MOUSEWHEEL: setScroll(scroll() - GET_WHEEL_DELTA_WPARAM(w) / 120.0 * S(90)); return 0;
    case WM_KEYDOWN:
        if (w == VK_DELETE && tab() && g_sidePanel == 0) cmd(C_DELPAGES);
        else SendMessageW(hView, m, w, l);
        return 0;
    case WM_VSCROLL: {
        SCROLLINFO s{sizeof s, SIF_ALL};
        GetScrollInfo(h, SB_VERT, &s);
        double p = s.nPos;
        switch (LOWORD(w)) {
        case SB_LINEUP: p -= S(40); break;
        case SB_LINEDOWN: p += S(40); break;
        case SB_PAGEUP: p -= s.nPage; break;
        case SB_PAGEDOWN: p += s.nPage; break;
        case SB_THUMBTRACK: case SB_THUMBPOSITION: p = s.nTrackPos; break;
        default: return 0;
        }
        setScroll(p);
        return 0;
    }
    }
    return DefWindowProcW(h, m, w, l);
}
void sideRegister() {
    WNDCLASSW c{};
    c.style = CS_DBLCLKS;
    c.lpfnWndProc = proc;
    c.hInstance = g_inst;
    c.lpszClassName = L"MinhPDFSide";
    RegisterClassW(&c);
}
