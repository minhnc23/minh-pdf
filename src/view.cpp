// Khung xem trang: bố cục, vẽ, cuộn, zoom, chọn chữ, công cụ chú thích.
#include "app.h"
#include <windowsx.h>
#include <gdiplus.h>
#include <algorithm>
#include <cmath>

std::vector<std::unique_ptr<Tab>> tabs;
int curTab = -1;
Tool g_tool = Tool::Select;
COLORREF g_color = RGB(220, 38, 38), g_markColor = RGB(255, 224, 70);
double g_width = 2, g_fontSize = 14;
PageColors g_pageColors = PageColors::Normal;
bool g_full = false;

struct Tile { Pixels px; int rev = 0, structure = 0; unsigned use = 0; };
static std::map<TileKey, Tile> cache;
static size_t cacheBytes = 0;
static unsigned useTick = 0;
static std::vector<TileReq> wantTiles, wantThumbs;

struct Pos { int page = -1; double u = 0, v = 0; PtD p; };
enum class Drag { None, Pan, Text, Shape, Pen, Erase, MoveAnn, SizeAnn, Form, Area };
static Drag drag = Drag::None;
static POINT dragStart, dragLast;
static double dragSx, dragSy;
static Pos dragPos;
static std::vector<POINT> penPts;
static RcD annStart;
static LinkInfo downLink;
static bool moved = false;
static Pixels stampImg;
static HWND hEdit = nullptr;
static Pos editPos;
static int editIndex = -1;
static double editSize;
static COLORREF editColor;
static std::vector<int> recentHover;
static bool haveMeasure = false;
static int measPage; static PtD measA, measB;

bool nightTone() { return g_pageColors == PageColors::Night; }
static COLORREF pageBg() { return g_pageColors == PageColors::Night ? RGB(30, 30, 30) : g_pageColors == PageColors::Sepia ? RGB(0xF6, 0xEC, 0xD8) : RGB(255, 255, 255); }

// ---------------------------------------------------------------- bố cục

static RECT client() { RECT r; GetClientRect(hView, &r); return r; }
static int gap() { return S(12); }

static void computeFit(Tab& t) {
    if (!t.fit || !t.doc->pageCount()) return;
    RECT c = client();
    int first = t.two ? t.cur / 2 * 2 : t.cur;
    double w = 0, h = 0;
    for (int i = first; i < std::min(first + (t.two ? 2 : 1), t.doc->pageCount()); ++i) {
        PtD s = t.doc->pageSize(i);
        if (t.rot & 1) std::swap(s.x, s.y);
        w += s.x;
        h = std::max(h, s.y);
    }
    if (t.two && first + 1 >= t.doc->pageCount()) w *= 2;
    double px = g_dpi / 72.0;
    int m = g_full ? 0 : gap();
    double zw = (c.right - 2 * m - (t.two ? gap() + 2 : 1)) / (w * px), zh = (c.bottom - 2 * m) / (h * px);
    t.zoom = std::clamp(t.fit == 1 ? zw : std::min(zw, zh), 0.05, 64.0);
}
static void computeLayout(Tab& t) {
    int n = t.doc->pageCount(), cols = t.two ? 2 : 1;
    t.structure = t.doc->structure;
    t.cur = std::clamp(t.cur, 0, std::max(0, n - 1));
    computeFit(t);
    t.pr.assign(n, {});
    t.vis.assign(n, 0);
    double px = t.zoom * g_dpi / 72, W = 0, y = g_full && t.fit == 2 ? 0 : gap();
    auto size = [&](int i) { PtD s = t.doc->pageSize(i); if (t.rot & 1) std::swap(s.x, s.y); return PtD{std::max(1.0, std::round(s.x * px)), std::max(1.0, std::round(s.y * px))}; };
    int from = 0, to = n;
    if (!t.cont) { from = t.cur / cols * cols; to = std::min(n, from + cols); }
    for (int i = from; i < to; ++i) {
        PtD a = size(i);
        W = std::max(W, t.two ? a.x * 2 + gap() : a.x);
    }
    RECT c = client();
    W += (g_full && t.fit == 2 ? 0 : 2 * gap());
    double full = std::max(W, (double)c.right);
    for (int i = from; i < to; i += cols) {
        PtD a = size(i);
        double h = a.y, x = std::floor((full - a.x) / 2);
        if (t.two) {
            x = std::floor(full / 2 - a.x - gap() / 2);
            if (i + 1 < to) {
                PtD b = size(i + 1);
                h = std::max(h, b.y);
                t.pr[i + 1] = {std::floor(full / 2 + (gap() + 1) / 2), y + std::floor((h - b.y) / 2), b.x, b.y};
                t.vis[i + 1] = 1;
            }
        }
        t.pr[i] = {x, y + std::floor((h - a.y) / 2), a.x, a.y};
        t.vis[i] = 1;
        y += h + gap();
    }
    if (g_full && t.fit == 2) y -= gap();
    t.W = W;
    t.H = y;
    if (t.H < c.bottom)  // canh giữa theo chiều dọc
        for (auto& r : t.pr) r.t += std::floor((c.bottom - t.H) / 2);
}
static void applyScroll(Tab& t) {
    RECT c = client();
    t.sx = std::round(std::clamp(t.sx, 0.0, std::max(0.0, t.W - c.right)));
    t.sy = std::round(std::clamp(t.sy, 0.0, std::max(0.0, t.H - c.bottom)));
    SCROLLINFO s{sizeof s, SIF_ALL};
    s.nMax = (int)t.H - 1; s.nPage = c.bottom; s.nPos = (int)t.sy;
    SetScrollInfo(hView, SB_VERT, &s, TRUE);
    s.nMax = (int)t.W - 1; s.nPage = c.right; s.nPos = (int)t.sx;
    SetScrollInfo(hView, SB_HORZ, &s, TRUE);
}
static void updateCur(Tab& t) {
    if (!t.cont) return;
    RECT c = client();
    double y = t.sy + c.bottom / 3.0;
    int best = t.cur;
    if (t.sy <= 0) best = 0;
    else {
        auto it = std::partition_point(t.pr.begin(), t.pr.end(), [&](const RcD& r) { return r.t + r.b + gap() < y; });
        if (it != t.pr.end()) best = (int)(it - t.pr.begin());
        if (t.sy >= t.H - c.bottom - 1 && t.H > c.bottom && !t.pr.empty() && t.pr.back().t < t.sy + c.bottom) best = std::max(best, (int)t.pr.size() - 1);
    }
    if (best != t.cur) {
        t.cur = best;
        sideCurPage();
        updateUi();
    }
}
static void placeEditor();
void viewInvalidate() { InvalidateRect(hView, nullptr, FALSE); }
void viewScrollTo(double x, double y) {
    Tab* t = tab();
    if (!t) return;
    t->sx = x;
    t->sy = y;
    applyScroll(*t);
    updateCur(*t);
    placeEditor();
    viewInvalidate();
}
void viewLayout(bool keep) {
    Tab* t = tab();
    if (!t) {
        SCROLLINFO s{sizeof s, SIF_ALL};
        SetScrollInfo(hView, SB_VERT, &s, TRUE);
        SetScrollInfo(hView, SB_HORZ, &s, TRUE);
        viewInvalidate();
        return;
    }
    static bool busy = false;  // SetScrollInfo có thể gây WM_SIZE lồng nhau
    if (busy) return;
    busy = true;
    int pg = t->cur;
    double fy = 0, fx = .5;
    RECT c = client();
    if (keep && pg < (int)t->pr.size() && t->pr[pg].b > 0) {
        fy = (t->sy - t->pr[pg].t) / t->pr[pg].b;
        fx = (t->sx + c.right / 2.0 - t->pr[pg].l) / t->pr[pg].r;
    }
    for (int i = 0; i < 2; ++i) {  // lần hai: thanh cuộn vừa hiện làm đổi chiều rộng
        computeLayout(*t);
        c = client();
        pg = t->cur;
        if (keep && pg < (int)t->pr.size()) {
            t->sy = t->pr[pg].t + fy * t->pr[pg].b;
            t->sx = t->pr[pg].l + fx * t->pr[pg].r - c.right / 2.0;
        }
        applyScroll(*t);
        if (client().right == c.right && client().bottom == c.bottom) break;
    }
    busy = false;
    if (keep) updateCur(*t);
    placeEditor();
    viewInvalidate();
    updateUi();
}
void viewGoto(int pg, double v, bool history) {
    Tab* t = tab();
    if (!t || !t->doc->pageCount()) return;
    pg = std::clamp(pg, 0, t->doc->pageCount() - 1);
    if (history) t->back.push_back(t->cur);
    if (!t->cont || t->fit) { t->cur = pg; computeLayout(*t); }
    t->cur = pg;
    t->sy = t->pr[pg].t + v * t->pr[pg].b - (v > 0 ? client().bottom / 3.0 : gap());
    applyScroll(*t);
    placeEditor();
    viewInvalidate();
    sideCurPage();
    updateUi();
}
void viewZoom(double z, POINT* at) {
    Tab* t = tab();
    if (!t || t->pr.empty()) return;
    z = std::clamp(z, .1, 64.0);
    RECT c = client();
    POINT p = at ? *at : POINT{c.right / 2, c.bottom / 2};
    int pg = t->cur;
    for (size_t i = 0; i < t->pr.size(); ++i)
        if (t->vis[i] && p.y + t->sy >= t->pr[i].t && p.y + t->sy < t->pr[i].t + t->pr[i].b + gap() && (!t->two || p.x + t->sx < t->pr[i].l + t->pr[i].r + gap())) { pg = (int)i; break; }
    double u = (p.x + t->sx - t->pr[pg].l) / t->pr[pg].r, v = (p.y + t->sy - t->pr[pg].t) / t->pr[pg].b;
    t->fit = 0;
    t->zoom = z;
    computeLayout(*t);
    t->sx = t->pr[pg].l + u * t->pr[pg].r - p.x;
    t->sy = t->pr[pg].t + v * t->pr[pg].b - p.y;
    applyScroll(*t);
    updateCur(*t);
    placeEditor();
    viewInvalidate();
    updateUi();
}
void viewFit(int m) {
    Tab* t = tab();
    if (!t) return;
    t->fit = m;
    if (!m) t->zoom = 1;
    viewLayout();
}

// ---------------------------------------------------------------- toạ độ

static Pos posAt(int x, int y, int lock = -1) {
    Pos r;
    Tab* t = tab();
    if (!t) return r;
    double dx = x + t->sx, dy = y + t->sy;
    for (int i = 0; i < (int)t->pr.size(); ++i) {
        const RcD& p = t->pr[i];
        if (!t->vis[i] || (lock >= 0 ? i != lock : dx < p.l || dx >= p.l + p.r || dy < p.t || dy >= p.t + p.b)) continue;
        r.page = i;
        r.u = (dx - p.l) / p.r;
        r.v = (dy - p.t) / p.b;
        if (lock >= 0) { r.u = std::clamp(r.u, 0.0, 1.0); r.v = std::clamp(r.v, 0.0, 1.0); }
        r.p = t->doc->unitToPage(i, t->rot).map(r.u, r.v);
        break;
    }
    return r;
}
static Pos nearestPos(int x, int y) {
    Pos r = posAt(x, y);
    Tab* t = tab();
    if (r.page >= 0 || !t) return r;
    double best = 1e18, dx = x + t->sx, dy = y + t->sy;
    int pg = -1;
    for (int i = 0; i < (int)t->pr.size(); ++i) {
        if (!t->vis[i]) continue;
        const RcD& p = t->pr[i];
        double ex = std::max({p.l - dx, 0.0, dx - p.l - p.r}), ey = std::max({p.t - dy, 0.0, dy - p.t - p.b});
        if (double d = ex * ex + ey * ey; d < best) { best = d; pg = i; }
    }
    return pg < 0 ? r : posAt(x, y, pg);
}
static PtD toScreen(Tab& t, int pg, PtD p) {
    PtD u = t.doc->unitToPage(pg, t.rot).inverse().map(p.x, p.y);
    return {t.pr[pg].l + u.x * t.pr[pg].r - t.sx, t.pr[pg].t + u.y * t.pr[pg].b - t.sy};
}
static RECT rectToScreen(Tab& t, int pg, const RcD& r) {
    PtD a = toScreen(t, pg, {r.l, r.t}), b = toScreen(t, pg, {r.r, r.b});
    return {(LONG)std::floor(std::min(a.x, b.x)), (LONG)std::floor(std::min(a.y, b.y)), (LONG)std::ceil(std::max(a.x, b.x)), (LONG)std::ceil(std::max(a.y, b.y))};
}
static RcD screenToRect(int pg, const RECT& r) {
    Tab* t = tab();
    auto m = [&](int x, int y) { return t->doc->unitToPage(pg, t->rot).map((x + t->sx - t->pr[pg].l) / t->pr[pg].r, (y + t->sy - t->pr[pg].t) / t->pr[pg].b); };
    PtD a = m(r.left, r.top), b = m(r.right, r.bottom);
    return {std::min(a.x, b.x), std::max(a.y, b.y), std::max(a.x, b.x), std::min(a.y, b.y)};
}

// ---------------------------------------------------------------- bộ đệm ảnh trang

static void evict() {
    const size_t limit = 160u << 20;
    while (cacheBytes > limit) {
        auto b = cache.end();
        for (auto it = cache.begin(); it != cache.end(); ++it)
            if (b == cache.end() || it->second.use < b->second.use) b = it;
        if (b == cache.end() || b->second.use + 2 >= useTick) return;
        cacheBytes -= b->second.px.px.size() * 4;
        cache.erase(b);
    }
}
void viewForget(Doc* d) {
    for (auto it = cache.begin(); it != cache.end();)
        if (it->first.doc == d) { cacheBytes -= it->second.px.px.size() * 4; it = cache.erase(it); } else ++it;
}
void viewTileDone(TileDone* r) {
    std::unique_ptr<TileDone> d(r);
    if (d->q.doc->closed || d->q.structure != d->q.doc->structure) return;
    Tile& t = cache[d->q.k];
    cacheBytes -= t.px.px.size() * 4;
    t.px = std::move(d->px);
    t.rev = d->q.rev;
    t.structure = d->q.structure;
    t.use = useTick;
    cacheBytes += t.px.px.size() * 4;
    evict();
    if (d->q.thumb) sideRefresh();
    else viewInvalidate();
}
static void blit(HDC dc, const Pixels& p, int x, int y, int w, int h) {
    BITMAPINFO bi{};
    bi.bmiHeader = {sizeof(BITMAPINFOHEADER), p.w, -p.h, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
    if (w == p.w && h == p.h) SetDIBitsToDevice(dc, x, y, w, h, 0, 0, 0, p.h, p.px.data(), &bi, DIB_RGB_COLORS);
    else StretchDIBits(dc, x, y, w, h, 0, 0, p.w, p.h, p.px.data(), &bi, DIB_RGB_COLORS, SRCCOPY);
}
const Pixels* viewThumb(Tab* t, int pg, int w, int h, std::vector<TileReq>& want) {
    TileKey k{t->doc.get(), pg, w, h, 0, 0, 0, (int)g_pageColors};
    auto it = cache.find(k);
    bool ok = it != cache.end() && it->second.structure == t->doc->structure;
    if (!ok || it->second.rev != t->doc->pageRev(pg)) want.push_back({k, t->doc, w, h, 0, t->doc->structure, true});
    if (!ok) return nullptr;
    it->second.use = useTick;
    return &it->second.px;
}
void viewSetThumbs(std::vector<TileReq> v) {
    wantThumbs = std::move(v);
    rendererWant(wantTiles, wantThumbs);
}
static void pageTiles(Tab& t, int pg, const RECT& clip, HDC dc, std::vector<TileReq>& want) {
    const RcD& r = t.pr[pg];
    int X = (int)(r.l - t.sx), Y = (int)(r.t - t.sy), pw = (int)r.r, ph = (int)r.b;
    bool whole = (long long)pw * ph <= 6000000;
    int tw = whole ? pw : 1024, thh = whole ? ph : 1024;
    int x0 = std::max(0, (int)clip.left - X) / tw, x1 = (std::min((int)clip.right - X, pw) - 1) / tw;
    int y0 = std::max(0, (int)clip.top - Y) / thh, y1 = (std::min((int)clip.bottom - Y, ph) - 1) / thh;
    struct Need { TileKey k; int w, h; const Tile* t; };
    std::vector<Need> list;
    bool missing = false;
    for (int j = y0; j <= y1; ++j)
        for (int i = x0; i <= x1; ++i) {
            TileKey k{t.doc.get(), pg, pw, ph, i * tw, j * thh, t.rot, (int)g_pageColors};
            int w = std::min(tw, pw - k.x), h = std::min(thh, ph - k.y);
            auto it = cache.find(k);
            const Tile* tl = it != cache.end() && it->second.structure == t.doc->structure ? &it->second : nullptr;
            if (tl) it->second.use = useTick;
            if (!tl || tl->rev != t.doc->pageRev(pg)) want.push_back({k, t.doc, w, h, 0, t.doc->structure, false});
            missing = missing || !tl;
            list.push_back({k, w, h, tl});
        }
    if (!dc) return;
    if (missing) {  // tạm phóng ảnh có sẵn ở mức zoom khác trong lúc chờ
        const Tile* best = nullptr;
        TileKey bk{};
        auto it = cache.lower_bound(TileKey{t.doc.get(), pg, 0, 0, 0, 0, 0, 0});
        for (; it != cache.end() && it->first.doc == t.doc.get() && it->first.page == pg; ++it)
            if (it->first.rot == t.rot && it->first.colors == (int)g_pageColors && it->second.structure == t.doc->structure &&
                it->second.px.w == it->first.pw && it->second.px.h == it->first.ph && (!best || it->first.pw > bk.pw)) { best = &it->second; bk = it->first; }
        if (best) { SetStretchBltMode(dc, COLORONCOLOR); blit(dc, best->px, X, Y, pw, ph); }
    }
    for (auto& n : list) if (n.t) blit(dc, n.t->px, X + n.k.x, Y + n.k.y, n.w, n.h);
}

// ---------------------------------------------------------------- vẽ

static bool selRange(Tab& t, int pg, int& a, int& n) {
    if (t.selP0 < 0) return false;
    int p0 = t.selP0, c0 = t.selC0, p1 = t.selP1, c1 = t.selC1;
    if (p0 > p1 || (p0 == p1 && c0 > c1)) { std::swap(p0, p1); std::swap(c0, c1); }
    if (pg < p0 || pg > p1) return false;
    FPDF_TEXTPAGE tp = t.doc->text(pg);
    int total = tp ? FPDFText_CountChars(tp) : 0;
    a = pg == p0 ? c0 : 0;
    int e = pg == p1 ? c1 + 1 : total;
    n = std::min(e, total) - a;
    return n > 0;
}
static void drawStart(HDC dc, const RECT& c) {
    fill(dc, c, th.bg);
    int w = std::min((int)c.right - S(60), S(640)), x = (c.right - w) / 2, y = std::max(S(30), (int)c.bottom / 2 - S(230));
    text(dc, APP_NAME, {x, y, x + w, y + S(34)}, th.text, F_TITLE);
    text(dc, T(L"Đọc, chú thích và sắp xếp PDF", L"Read, annotate and organize PDFs"), {x, y + S(36), x + w, y + S(58)}, th.dim);
    y += S(76);
    roundRect(dc, {x, y, x + S(150), y + S(36)}, S(6), th.accent);
    icon(dc, IC_folder_open, x + S(16), y + S(9), S(18), th.accentText);
    text(dc, T(L"Mở file PDF", L"Open a PDF"), {x + S(42), y, x + S(150), y + S(36)}, th.accentText, F_BOLD);
    roundRect(dc, {x + S(160), y, x + S(340), y + S(36)}, S(6), th.field, 255, th.line);
    icon(dc, IC_scan, x + S(174), y + S(9), S(18), th.accent);
    text(dc, T(L"Scan/ảnh thành PDF", L"Scans to PDF"), {x + S(200), y, x + S(338), y + S(36)}, th.text, F_BOLD);
    text(dc, T(L"hoặc kéo thả PDF, ảnh scan vào đây", L"or drop PDFs or scans here"), {x + S(354), y, x + w, y + S(36)}, th.dim);
    y += S(60);
    if (recents.empty()) return;
    text(dc, T(L"Mở gần đây", L"Recent"), {x, y, x + w, y + S(22)}, th.text, F_BOLD);
    y += S(28);
    for (size_t i = 0; i < recents.size() && i < 8 && y + S(44) < c.bottom; ++i, y += S(44)) {
        if (!recentHover.empty() && recentHover[0] == (int)i) roundRect(dc, {x - S(8), y, x + w, y + S(42)}, S(6), th.hover);
        const std::wstring& p = recents[i].path;
        size_t s = p.find_last_of(L"\\/");
        icon(dc, IC_file_text, x, y + S(10), S(22), th.accent);
        text(dc, p.substr(s + 1), {x + S(34), y + S(3), x + w - S(8), y + S(22)}, th.text);
        text(dc, p.substr(0, s), {x + S(34), y + S(21), x + w - S(8), y + S(39)}, th.dim, F_SMALL, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_PATH_ELLIPSIS | DT_NOPREFIX);
    }
}
static int startHit(int mx, int my) {  // -3: nút chuyển scan, -2: nút mở, >=0: file gần đây, -1: không trúng
    RECT c = client();
    int w = std::min((int)c.right - S(60), S(640)), x = (c.right - w) / 2, y = std::max(S(30), (int)c.bottom / 2 - S(230)) + S(76);
    if (mx >= x && mx < x + S(150) && my >= y && my < y + S(36)) return -2;
    if (mx >= x + S(160) && mx < x + S(340) && my >= y && my < y + S(36)) return -3;
    y += S(88);
    int i = my < y ? -1 : (my - y) / S(44);
    return i >= 0 && i < (int)std::min<size_t>(recents.size(), 8) && mx >= x - S(8) && mx < x + w ? i : -1;
}
static RECT annRect(Tab& t) {
    RcD r = t.ann.rect;
    return rectToScreen(t, t.ann.page, r);
}
static void drawArrow(Gdiplus::Graphics& g, Gdiplus::Pen& p, POINT a, POINT b, double w) {
    double len = std::hypot(b.x - a.x, b.y - a.y);
    if (len < 1) return;
    double ux = (b.x - a.x) / len, uy = (b.y - a.y) / len, k = tab()->zoom * g_dpi / 72, hd = std::min((w * 4 + 5) * k, len), q = hd * .42;
    g.DrawLine(&p, (float)a.x, (float)a.y, (float)(b.x - ux * hd * .7), (float)(b.y - uy * hd * .7));
    Gdiplus::Color c;
    p.GetColor(&c);
    Gdiplus::SolidBrush br(c);
    Gdiplus::PointF f[] = {{(float)b.x, (float)b.y}, {(float)(b.x - ux * hd - uy * q), (float)(b.y - uy * hd + ux * q)}, {(float)(b.x - ux * hd + uy * q), (float)(b.y - uy * hd - ux * q)}};
    g.FillPolygon(&br, f, 3);
}
static std::wstring measureText() {
    double mm = std::hypot(measB.x - measA.x, measB.y - measA.y) * 25.4 / 72;
    return pretty(mm, 1) + L" mm";
}
static void paint() {
    BackBuffer b(hView);
    HDC dc = b.dc;
    Tab* t = tab();
    ++useTick;
    if (!t) { drawStart(dc, b.rc); wantTiles.clear(); rendererWant({}, wantThumbs); return; }
    if (t->structure != t->doc->structure) { b.rc = client(); computeLayout(*t); applyScroll(*t); }
    fill(dc, b.rc, g_full ? RGB(0, 0, 0) : th.canvas);
    std::vector<TileReq> want;
    int first = -1, last = -1;
    using namespace Gdiplus;
    for (int i = 0; i < (int)t->pr.size(); ++i) {
        if (!t->vis[i]) continue;
        const RcD& r = t->pr[i];
        RECT s{(LONG)(r.l - t->sx), (LONG)(r.t - t->sy), (LONG)(r.l - t->sx + r.r), (LONG)(r.t - t->sy + r.b)};
        if (s.bottom <= 0) continue;
        if (s.top >= b.rc.bottom) break;
        if (first < 0) first = i;
        last = i;
        if (!g_full) {
            RECT o{s.left - 1, s.top - 1, s.right + 1, s.bottom + 1};
            fill(dc, o, g_dark ? RGB(12, 12, 14) : RGB(184, 191, 202));
        }
        fill(dc, s, pageBg());
        pageTiles(*t, i, b.rc, dc, want);
    }
    Graphics g(dc);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    // Kết quả tìm kiếm và vùng chọn
    if (first >= 0) {
        PdfTryLock l;
        if (l.ok) {
            auto it = std::lower_bound(t->hits.begin(), t->hits.end(), first, [](const Hit& h, int p) { return h.page < p; });
            int shown = 0;
            for (; it != t->hits.end() && it->page <= last && shown < 800; ++it, ++shown) {
                bool cur = t->hit == (int)(it - t->hits.begin());
                SolidBrush br(cur ? Color(120, 255, 120, 0) : Color(90, 255, 200, 0));
                for (auto& q : t->doc->rangeRects(it->page, it->start, it->count)) {
                    RECT s = rectToScreen(*t, it->page, q);
                    g.FillRectangle(&br, (INT)s.left - 1, (INT)s.top - 1, (INT)(s.right - s.left) + 2, (INT)(s.bottom - s.top) + 2);
                }
            }
            SolidBrush sel(Color(g_pageColors == PageColors::Night ? 110 : 80, 40, 120, 255));
            for (int p = first; p <= last; ++p) {
                int a, n;
                if (!t->vis[p] || !selRange(*t, p, a, n)) continue;
                for (auto& q : t->doc->rangeRects(p, a, n)) {
                    RECT s = rectToScreen(*t, p, q);
                    g.FillRectangle(&sel, (INT)s.left, (INT)s.top, (INT)(s.right - s.left), (INT)(s.bottom - s.top));
                }
            }
        } else if (t->selP0 >= 0 || !t->hits.empty()) SetTimer(hView, 2, 15, nullptr);
    }
    // Chú thích đang chọn
    if (t->ann.index >= 0 && t->ann.page < (int)t->pr.size() && t->vis[t->ann.page]) {
        RECT r = annRect(*t);
        Pen p(Color(255, 29, 91, 214), 1.5f);
        p.SetDashStyle(DashStyleDash);
        g.DrawRectangle(&p, (INT)r.left - 3, (INT)r.top - 3, (INT)(r.right - r.left) + 6, (INT)(r.bottom - r.top) + 6);
        if (t->ann.movable && t->ann.subtype != FPDF_ANNOT_TEXT) {
            int k = S(9);
            fill(dc, {r.right + 3 - k / 2, r.bottom + 3 - k / 2, r.right + 3 + k / 2, r.bottom + 3 + k / 2}, RGB(29, 91, 214));
        }
    }
    // Hình đang vẽ
    if (drag == Drag::Shape || drag == Drag::Pen || drag == Drag::Area) {
        double k = t->zoom * g_dpi / 72;
        Pen p(Color(255, GetRValue(g_color), GetGValue(g_color), GetBValue(g_color)), (REAL)std::max(1.0, g_width * k));
        p.SetStartCap(LineCapRound);
        p.SetLineJoin(LineJoinRound);
        if (g_tool != Tool::Arrow) p.SetEndCap(LineCapRound);
        int x = std::min(dragStart.x, dragLast.x), y = std::min(dragStart.y, dragLast.y), w = std::abs(dragStart.x - dragLast.x), h = std::abs(dragStart.y - dragLast.y);
        if (drag == Drag::Area) {
            SolidBrush br(Color(40, 29, 91, 214));
            Pen q(Color(255, 29, 91, 214), 1);
            g.FillRectangle(&br, x, y, w, h);
            g.DrawRectangle(&q, x, y, w, h);
        } else if (drag == Drag::Pen) {
            std::vector<PointF> f;
            for (auto& q : penPts) f.push_back({(REAL)q.x, (REAL)q.y});
            if (f.size() > 1) g.DrawLines(&p, f.data(), (INT)f.size());
        } else if (g_tool == Tool::Area) {
            SolidBrush br(Color(110, GetRValue(g_markColor), GetGValue(g_markColor), GetBValue(g_markColor)));
            g.FillRectangle(&br, x, y, w, h);
        } else if (g_tool == Tool::Rect) g.DrawRectangle(&p, x, y, w, h);
        else if (g_tool == Tool::Ellipse) g.DrawEllipse(&p, x, y, w, h);
        else if (g_tool == Tool::Arrow) drawArrow(g, p, dragStart, dragLast, g_width);
        else if (g_tool == Tool::Line) g.DrawLine(&p, (INT)dragStart.x, (INT)dragStart.y, (INT)dragLast.x, (INT)dragLast.y);
    }
    if (g_tool == Tool::Measure && haveMeasure && measPage < (int)t->pr.size() && t->vis[measPage]) {
        PtD a = toScreen(*t, measPage, measA), e = toScreen(*t, measPage, measB);
        Pen p(Color(255, 220, 38, 38), 2);
        p.SetLineCap(LineCapArrowAnchor, LineCapArrowAnchor, DashCapFlat);
        g.DrawLine(&p, (REAL)a.x, (REAL)a.y, (REAL)e.x, (REAL)e.y);
        std::wstring s = measureText();
        int w = textWidth(s, F_BOLD) + S(16), x = (int)((a.x + e.x) / 2) - w / 2, y = (int)((a.y + e.y) / 2) - S(32);
        roundRect(dc, {x, y, x + w, y + S(24)}, S(5), RGB(220, 38, 38));
        text(dc, s, {x, y, x + w, y + S(24)}, RGB(255, 255, 255), F_BOLD, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    }
    if (!t->doc->pageCount()) text(dc, T(L"Tài liệu chưa có trang nào", L"This document has no pages"), b.rc, th.dim, F_UI, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
    // Vẽ sẵn trang kế và trang trước để cuộn mượt
    if (want.empty() && first >= 0)
        for (int i : {last + 1, first - 1})
            if (i >= 0 && i < (int)t->pr.size() && t->vis[i] && t->pr[i].r * t->pr[i].b <= 6e6) {
                RECT all{(LONG)(t->pr[i].l - t->sx), (LONG)(t->pr[i].t - t->sy), 0, 0};
                all.right = all.left + (LONG)t->pr[i].r;
                all.bottom = all.top + (LONG)t->pr[i].b;
                pageTiles(*t, i, all, nullptr, want);
            }
    wantTiles = std::move(want);
    rendererWant(wantTiles, wantThumbs);
}

// ---------------------------------------------------------------- chọn chữ

bool viewHasSel() { Tab* t = tab(); return t && t->selP0 >= 0; }
void viewClearSel() { if (Tab* t = tab()) { t->selP0 = -1; viewInvalidate(); } }
std::wstring viewSelText() {
    Tab* t = tab();
    std::wstring s;
    if (!t || t->selP0 < 0) return s;
    PdfLock l;
    for (int p = std::min(t->selP0, t->selP1); p <= std::max(t->selP0, t->selP1); ++p) {
        int a, n;
        if (!selRange(*t, p, a, n)) continue;
        if (!s.empty()) s += L"\r\n";
        s += t->doc->rangeText(p, a, n);
    }
    return s;
}
void viewCopy() {
    Tab* t = tab();
    if (!t) return;
    if (!(FPDF_GetDocPermissions(t->doc->d) & 16)) { message(T(L"Tài liệu này được đặt là không cho sao chép.", L"This document does not allow copying."), MB_ICONWARNING); return; }
    std::wstring s = viewSelText();
    if (s.empty() && t->ann.index >= 0) s = t->ann.text;
    if (s.empty()) return;
    setClipText(s);
    status(T(L"Đã sao chép.", L"Copied."));
}
void viewSelectAll() {
    Tab* t = tab();
    if (!t || !t->doc->pageCount()) return;
    PdfLock l;
    t->selP0 = 0;
    t->selC0 = 0;
    t->selP1 = t->doc->pageCount() - 1;
    FPDF_TEXTPAGE tp = t->doc->text(t->selP1);
    t->selC1 = std::max(0, (tp ? FPDFText_CountChars(tp) : 1) - 1);
    viewInvalidate();
}
static void askName(const std::vector<std::pair<int, int>>& made);  // trang, chỉ số
bool viewApplyMark(Mark m) {
    Tab* t = tab();
    if (!t || t->selP0 < 0) return false;
    std::vector<std::pair<int, int>> made;
    int p0 = std::min(t->selP0, t->selP1), p1 = std::max(t->selP0, t->selP1);
    if (p1 - p0 > 200) return false;
    for (int p = p0; p <= p1; ++p) {
        int a, n;
        if (!selRange(*t, p, a, n)) continue;
        PdfLock l;
        int i = t->doc->addMark(p, m, t->doc->rangeRects(p, a, n), m == Mark::Highlight ? g_markColor : g_color, t->doc->rangeText(p, a, n).substr(0, 500));
        if (i >= 0) {
            made.push_back({p, i});
            sidePageEdited(p);
        }
    }
    t->selP0 = -1;
    viewInvalidate();
    updateUi();
    askName(made);
    return !made.empty();
}

// ---------------------------------------------------------------- chú thích

void viewSelectAnnot(const AnnotInfo& a) {
    Tab* t = tab();
    if (!t) return;
    t->ann = a;
    viewInvalidate();
}
static void selectAnnot(int pg, int idx) {
    Tab* t = tab();
    t->ann = {};
    if (idx >= 0) for (auto& a : t->doc->annots(pg)) if (a.index == idx) t->ann = a;
    viewInvalidate();
}
static void edited(int pg) {
    sidePageEdited(pg);
    viewInvalidate();
    updateUi();
}
// Hỏi tên cho chú thích vừa tạo. Bỏ qua thì giữ nguyên; Ctrl+Z một lần là bỏ cả chú thích lẫn tên.
static void askName(const std::vector<std::pair<int, int>>& made) {
    Tab* t = tab();
    if (!t || !g_askName || made.empty() || made[0].second < 0) return;
    selectAnnot(made[0].first, made[0].second);
    std::wstring old = t->ann.text;
    for (auto& c : old) if (c < 32) c = L' ';
    std::vector<Field> f{{Field::Edit, T(L"Tên hoặc nội dung chú thích:", L"Name or note:"), old}, {Field::Check, T(L"Luôn hỏi khi thêm chú thích", L"Always ask when adding annotations"), L"", {}, 1}};
    bool ok = form(hMain, T(L"Đặt tên chú thích", L"Name this annotation"), f, T(L"Lưu", L"Save"), T(L"Bỏ qua", L"Skip"));
    if (ok && !f[1].sel) { setAskName(false); status(T(L"Đã tắt. Bật lại trong Cài đặt.", L"Turned off. Turn it back on in Settings.")); }
    if (ok && f[0].value != old)
        for (auto& [p, i] : made) { t->doc->setAnnotText(p, i, f[0].value, false); edited(p); }
    t->ann = {};
    viewInvalidate();
    updateUi();
}
void viewDeleteAnnot() {
    Tab* t = tab();
    if (!t || t->ann.index < 0) return;
    int p = t->ann.page;
    t->doc->removeAnnot(p, t->ann.index);
    t->ann = {};
    edited(p);
}
static LRESULT CALLBACK editProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    if (m == WM_KEYDOWN && (w == VK_ESCAPE || (w == VK_RETURN && GetKeyState(VK_CONTROL) < 0))) {
        if (w == VK_ESCAPE && editIndex < 0) SetWindowTextW(h, L"");
        viewCommitText();
        return 0;
    }
    if (m == WM_CHAR && w == 10) return 0;
    if (m == WM_KILLFOCUS) PostMessageW(hView, WM_APP_LOSTEDIT, 0, 0);
    LRESULT r = DefSubclassProc(h, m, w, l);
    if (m == WM_CHAR || m == WM_KEYDOWN || m == WM_PASTE) placeEditor();
    return r;
}
static void placeEditor() {
    Tab* t = tab();
    if (!hEdit || !t || editPos.page >= (int)t->pr.size()) return;
    static double fz = 0;
    static HFONT f = nullptr;
    double z = editSize * t->zoom * g_dpi / 72;
    if (z != fz || !f) {
        HFONT n = CreateFontW(-(int)std::lround(z), 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Arial");
        SendMessageW(hEdit, WM_SETFONT, (WPARAM)n, TRUE);
        if (f) DeleteObject(f);
        f = n;
        fz = z;
    } else if ((HFONT)SendMessageW(hEdit, WM_GETFONT, 0, 0) != f) SendMessageW(hEdit, WM_SETFONT, (WPARAM)f, TRUE);
    std::wstring s(GetWindowTextLengthW(hEdit) + 1, 0);
    s.resize(GetWindowTextW(hEdit, s.data(), (int)s.size()));
    HDC dc = GetDC(hEdit);
    HGDIOBJ o = SelectObject(dc, f);
    RECT r{};
    DrawTextW(dc, (s + L"M").c_str(), -1, &r, DT_CALCRECT | DT_NOPREFIX | DT_EDITCONTROL);
    SelectObject(dc, o);
    ReleaseDC(hEdit, dc);
    int x = (int)(t->pr[editPos.page].l + editPos.u * t->pr[editPos.page].r - t->sx), y = (int)(t->pr[editPos.page].t + editPos.v * t->pr[editPos.page].b - t->sy);
    SetWindowPos(hEdit, nullptr, x - 2, y - 1, std::max((int)r.right + S(16), S(90)), (int)r.bottom + S(6), SWP_NOZORDER | SWP_NOACTIVATE);
}
static void openEditor(Pos p, const std::wstring& s, double size, COLORREF c, int index) {
    viewCommitText();
    editPos = p;
    editSize = size;
    editColor = c;
    editIndex = index;
    hEdit = CreateWindowExW(0, L"EDIT", s.c_str(), WS_CHILD | WS_BORDER | ES_MULTILINE | ES_AUTOHSCROLL | ES_WANTRETURN, 0, 0, 10, 10, hView, nullptr, g_inst, nullptr);
    SetWindowSubclass(hEdit, editProc, 1, 0);
    SendMessageW(hEdit, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, 0);
    placeEditor();
    ShowWindow(hEdit, SW_SHOW);
    SetFocus(hEdit);
    SendMessageW(hEdit, EM_SETSEL, -1, -1);
}
void viewCommitText() {
    if (!hEdit) return;
    HWND h = hEdit;
    hEdit = nullptr;
    std::wstring s(GetWindowTextLengthW(h) + 1, 0);
    s.resize(GetWindowTextW(h, s.data(), (int)s.size()));
    RemoveWindowSubclass(h, editProc, 1);
    DestroyWindow(h);
    Tab* t = tab();
    if (!t) return;
    std::erase(s, L'\r');
    while (!s.empty() && iswspace(s.back())) s.pop_back();
    int pg = editPos.page;
    if (editIndex >= 0) {
        for (auto& a : t->doc->annots(pg))
            if (a.index == editIndex && a.text == s && a.color == editColor && a.fontSize == editSize) { viewInvalidate(); return; }
        PdfLock l;
        t->doc->pushUndo();
        FPDFPage_RemoveAnnot(t->doc->page(pg), editIndex);
        t->doc->touch(pg);
        if (!s.empty()) t->doc->addText(pg, editPos.p, s, editColor, editSize, t->rot);
    } else if (s.empty()) return;
    else if (t->doc->addText(pg, editPos.p, s, editColor, editSize, t->rot) < 0) message(T(L"Không thêm được chữ vào trang.", L"Could not add the text."), MB_ICONERROR);
    t->ann = {};
    edited(pg);
}
void viewEditAnnot() {
    Tab* t = tab();
    if (!t || t->ann.index < 0) return;
    AnnotInfo a = t->ann;
    if (a.kind == "text") {
        Affine inv = t->doc->unitToPage(a.page, t->rot).inverse();
        PtD p = inv.map(a.rect.l, a.rect.t), q = inv.map(a.rect.r, a.rect.b);
        Pos o;
        o.page = a.page;
        o.u = std::min(p.x, q.x);
        o.v = std::min(p.y, q.y);
        o.p = t->doc->unitToPage(a.page, t->rot).map(o.u, o.v);
        openEditor(o, a.text, a.fontSize > 0 ? a.fontSize : 14, a.color, a.index);
        return;
    }
    std::vector<Field> f{{Field::Multi, T(L"Nội dung ghi chú:", L"Note:"), a.text}};
    if (!form(hMain, T(L"Sửa ghi chú", L"Edit note"), f, T(L"Lưu", L"Save")) || f[0].value == a.text) return;
    t->doc->setAnnotText(a.page, a.index, f[0].value);
    selectAnnot(a.page, a.index);
    edited(a.page);
}
void viewSetImage(Pixels p) { stampImg = std::move(p); viewSetTool(Tool::Image); }
void viewSetTool(Tool x) {
    viewCommitText();
    if (Tab* t = tab()) t->doc->killFormFocus();
    g_tool = x;
    haveMeasure = false;
    const wchar_t* s = L"";
    switch (x) {
    case Tool::Highlight: case Tool::Underline: case Tool::Strike: case Tool::Squiggly: s = T(L"Kéo chuột qua đoạn chữ cần đánh dấu. Nhấn Esc để thôi.", L"Drag over text to mark it. Press Esc to stop."); break;
    case Tool::Area: s = T(L"Kéo chuột thành khung để tô sáng cả vùng, kể cả trang scan hay hình vẽ. Nhấn Esc để thôi.", L"Drag a box to highlight any area, including scans and drawings. Press Esc to stop."); break;
    case Tool::Note: s = T(L"Bấm vào chỗ cần đặt ghi chú.", L"Click where the note should go."); break;
    case Tool::Text: s = T(L"Bấm vào chỗ cần viết chữ. Ctrl+Enter để xong.", L"Click where to type. Ctrl+Enter to finish."); break;
    case Tool::Image: s = T(L"Bấm vào chỗ cần đặt ảnh hoặc chữ ký.", L"Click where to place the image."); break;
    case Tool::Snapshot: s = T(L"Kéo một vùng để chép thành ảnh.", L"Drag an area to copy it as an image."); break;
    case Tool::Eraser: s = T(L"Bấm hoặc kéo qua chú thích để xoá.", L"Click or drag over annotations to erase them."); break;
    case Tool::Measure: s = T(L"Kéo để đo khoảng cách theo tỉ lệ 1:1.", L"Drag to measure a distance at 1:1 scale."); break;
    default: break;
    }
    status(s);
    viewInvalidate();
    updateUi();
}
void viewShowHit() {
    Tab* t = tab();
    if (!t || t->hit < 0 || t->hit >= (int)t->hits.size()) return;
    const Hit h = t->hits[t->hit];
    std::vector<RcD> r = t->doc->rangeRects(h.page, h.start, h.count);
    double v = 0, u = .5;
    if (!r.empty()) { PtD q = t->doc->unitToPage(h.page, t->rot).inverse().map(r[0].l, r[0].t); v = q.y; u = q.x; }
    // Không cuộn nếu kết quả đã nằm trong khung nhìn.
    RECT c = client();
    double x = t->pr[h.page].l + u * t->pr[h.page].r - t->sx, y = t->pr[h.page].t + v * t->pr[h.page].b - t->sy;
    if (!t->vis[h.page] || y < S(20) || y > c.bottom - S(40)) viewGoto(h.page, std::max(v, 1e-6));
    if (x < 0 || x > c.right - S(60)) viewScrollTo(t->pr[h.page].l + u * t->pr[h.page].r - c.right / 2.0, t->sy);
    viewInvalidate();
}

// ---------------------------------------------------------------- chuột

static bool markTool() { return g_tool == Tool::Highlight || g_tool == Tool::Underline || g_tool == Tool::Strike || g_tool == Tool::Squiggly; }
static bool shapeTool() { return g_tool == Tool::Rect || g_tool == Tool::Ellipse || g_tool == Tool::Line || g_tool == Tool::Arrow || g_tool == Tool::Area; }
static int mods() { return (GetKeyState(VK_SHIFT) < 0 ? FWL_EVENTFLAG_ShiftKey : 0) | (GetKeyState(VK_CONTROL) < 0 ? FWL_EVENTFLAG_ControlKey : 0); }
static double tol() { return S(4) / (tab()->zoom * g_dpi / 72); }

static bool onHandle(Tab& t, int x, int y) {
    if (t.ann.index < 0 || !t.ann.movable || t.ann.subtype == FPDF_ANNOT_TEXT || t.ann.page >= (int)t.pr.size() || !t.vis[t.ann.page]) return false;
    RECT r = annRect(t);
    return std::abs(x - r.right - 3) <= S(8) && std::abs(y - r.bottom - 3) <= S(8);
}
static void erase(int x, int y) {
    Tab* t = tab();
    Pos p = posAt(x, y);
    if (p.page < 0) return;
    int i = t->doc->hitAnnot(p.page, p.p, tol());
    if (i < 0) return;
    t->doc->removeAnnot(p.page, i);
    t->ann = {};
    edited(p.page);
}
static void placeImage(const Pos& p) {
    Tab* t = tab();
    PtD s = t->doc->pageSize(p.page);
    if (t->rot & 1) std::swap(s.x, s.y);
    double w = std::min(150.0, s.x * .5), h = w * stampImg.h / stampImg.w;
    if (h > s.y * .5) { h = s.y * .5; w = h * stampImg.w / stampImg.h; }
    double u = std::clamp(p.u - w / s.x / 2, 0.0, 1 - w / s.x), v = std::clamp(p.v - h / s.y / 2, 0.0, 1 - h / s.y);
    int i = t->doc->addImage(p.page, {u, v, u + w / s.x, v + h / s.y}, stampImg, t->rot);
    viewSetTool(Tool::Select);
    selectAnnot(p.page, i);
    edited(p.page);
    status(T(L"Kéo để di chuyển, kéo góc dưới phải để đổi kích thước.", L"Drag to move; drag the lower-right corner to resize."));
}
static void lDown(int x, int y) {
    Tab* t = tab();
    SetFocus(hView);
    if (!t) {
        int h = startHit(x, y);
        if (h == -2) cmd(C_OPEN); else if (h == -3) cmd(C_IMG2PDF); else if (h >= 0) cmd(C_RECENT0 + h);
        return;
    }
    if (hEdit) { viewCommitText(); return; }
    SetCapture(hView);
    dragStart = dragLast = {x, y};
    dragSx = t->sx;
    dragSy = t->sy;
    moved = false;
    downLink = {};
    Pos p = dragPos = posAt(x, y);
    if (g_tool == Tool::Hand) {
        drag = Drag::Pan;
        if (p.page >= 0) { PdfLock l; downLink = t->doc->linkAt(p.page, p.p); }
        return;
    }
    if (g_tool == Tool::Snapshot) { drag = Drag::Area; return; }
    if (g_tool == Tool::Select || markTool()) {
        PdfLock l;
        if (g_tool == Tool::Select) {
            if (onHandle(*t, x, y)) { drag = Drag::SizeAnn; annStart = t->ann.rect; return; }
            int ff = p.page >= 0 ? t->doc->formFieldAt(p.page, p.p) : -1;
            if (ff >= 0) {
                t->ann = {};
                t->selP0 = -1;
                t->doc->pushUndo();
                if (t->doc->focusPage >= 0 && t->doc->focusPage != p.page) t->doc->killFormFocus();
                t->doc->focusPage = p.page;
                FPDF_PAGE pg = t->doc->page(p.page);
                FORM_OnMouseMove(t->doc->form, pg, mods(), p.p.x, p.p.y);
                FORM_OnLButtonDown(t->doc->form, pg, mods(), p.p.x, p.p.y);
                drag = Drag::Form;
                viewInvalidate();
                return;
            }
            if (t->doc->focusPage >= 0) t->doc->killFormFocus();
            int i = p.page >= 0 ? t->doc->hitAnnot(p.page, p.p, tol() / 2) : -1;
            selectAnnot(p.page, i);
            if (i >= 0 && t->ann.movable) { t->selP0 = -1; drag = Drag::MoveAnn; annStart = t->ann.rect; return; }
            if (p.page >= 0) downLink = t->doc->linkAt(p.page, p.p);
        }
        Pos q = p.page >= 0 ? p : nearestPos(x, y);
        int c = q.page >= 0 ? t->doc->charAt(q.page, q.p, true) : -1;
        bool ext = GetKeyState(VK_SHIFT) < 0 && t->selP0 >= 0 && c >= 0;
        if (!ext) { t->selP0 = -1; dragPos = q; }
        else { t->selP1 = q.page; t->selC1 = c; }
        drag = c >= 0 ? Drag::Text : Drag::None;
        viewInvalidate();
        return;
    }
    if (p.page < 0) { ReleaseCapture(); return; }
    switch (g_tool) {
    case Tool::Pen: drag = Drag::Pen; penPts = {{x, y}}; break;
    case Tool::Eraser: drag = Drag::Erase; erase(x, y); break;
    case Tool::Measure: drag = Drag::Shape; haveMeasure = false; break;
    case Tool::Note: {
        ReleaseCapture();
        std::vector<Field> f{{Field::Multi, T(L"Nội dung ghi chú:", L"Note:"), L""}};
        if (form(hMain, T(L"Thêm ghi chú", L"Add note"), f, T(L"Thêm", L"Add"))) { t->doc->addNote(p.page, p.p, f[0].value, g_markColor, t->rot); edited(p.page); viewSetTool(Tool::Select); }
        break;
    }
    case Tool::Text: ReleaseCapture(); openEditor(p, L"", g_fontSize, g_color, -1); break;
    case Tool::Image: ReleaseCapture(); if (stampImg.w) placeImage(p); break;
    default: if (shapeTool()) drag = Drag::Shape;
    }
}
static POINT constrain(int x, int y) {
    if (GetKeyState(VK_SHIFT) >= 0) return {x, y};
    int dx = x - dragStart.x, dy = y - dragStart.y;
    if (g_tool == Tool::Area) return {x, y};
    if (g_tool == Tool::Rect || g_tool == Tool::Ellipse) {
        int m = std::max(std::abs(dx), std::abs(dy));
        return {dragStart.x + (dx < 0 ? -m : m), dragStart.y + (dy < 0 ? -m : m)};
    }
    double a = std::round(std::atan2(dy, dx) / (3.14159265 / 4)) * 3.14159265 / 4, l = std::hypot(dx, dy);
    return {dragStart.x + (LONG)std::lround(std::cos(a) * l), dragStart.y + (LONG)std::lround(std::sin(a) * l)};
}
static void hover(int x, int y) {
    Tab* t = tab();
    if (!t) {
        int h = startHit(x, y);
        SetCursor(LoadCursor(nullptr, h != -1 ? IDC_HAND : IDC_ARROW));
        std::vector<int> v;
        if (h >= 0) v = {h};
        if (v != recentHover) { recentHover = v; viewInvalidate(); }
        return;
    }
    LPCWSTR c = IDC_ARROW;
    std::wstring s;
    Pos p = posAt(x, y);
    if (g_tool == Tool::Hand) c = IDC_SIZEALL;
    else if (g_tool == Tool::Text) c = IDC_IBEAM;
    else if (g_tool != Tool::Select && !markTool()) c = IDC_CROSS;
    if (p.page >= 0 && (g_tool == Tool::Select || g_tool == Tool::Hand || markTool())) {
        PdfTryLock l;
        if (!l.ok) return;
        if (onHandle(*t, x, y)) c = IDC_SIZENWSE;
        else {
            int ff = g_tool == Tool::Select ? t->doc->formFieldAt(p.page, p.p) : -1, a = -1;
            LinkInfo k;
            if (ff >= 0) c = ff == FPDF_FORMFIELD_TEXTFIELD ? IDC_IBEAM : IDC_HAND;
            else if ((a = t->doc->hitAnnot(p.page, p.p, tol() / 2)) >= 0) {
                for (auto& i : t->doc->annots(p.page))
                    if (i.index == a) {
                        if (i.kind != "text" && !i.text.empty()) s = (i.author.empty() ? L"" : i.author + L": ") + i.text.substr(0, 400);
                        if (g_tool == Tool::Select) c = i.movable ? IDC_SIZEALL : IDC_ARROW;
                    }
            } else if (!markTool() && (k = t->doc->linkAt(p.page, p.p)).ok) {
                c = IDC_HAND;
                s = k.page >= 0 ? T(L"Đến trang ", L"Go to page ") + std::to_wstring(k.page + 1) : utf8to16(k.uri);
            } else if (g_tool != Tool::Hand && t->doc->charAt(p.page, p.p, false) >= 0) c = IDC_IBEAM;
            if (ff >= 0 && t->doc->focusPage == p.page) FORM_OnMouseMove(t->doc->form, t->doc->page(p.page), mods(), p.p.x, p.p.y);
        }
    }
    SetCursor(LoadCursorW(nullptr, c));
    tip(hView, s);
}
static void mMove(int x, int y) {
    Tab* t = tab();
    if (drag == Drag::None || !t) { hover(x, y); return; }
    if (std::abs(x - dragStart.x) > S(3) || std::abs(y - dragStart.y) > S(3)) moved = true;
    switch (drag) {
    case Drag::Pan: SetCursor(LoadCursor(nullptr, IDC_SIZEALL)); viewScrollTo(dragSx + dragStart.x - x, dragSy + dragStart.y - y); break;
    case Drag::Text: {
        if (!moved) break;
        RECT c = client();
        if (y < 0 || y > c.bottom || x < 0 || x > c.right) SetTimer(hView, 1, 40, nullptr); else KillTimer(hView, 1);
        PdfLock l;
        Pos q = nearestPos(x, y);
        int ch = q.page >= 0 ? t->doc->charAt(q.page, q.p, true) : -1;
        if (ch < 0) break;
        if (t->selP0 < 0) { t->selP0 = dragPos.page; t->selC0 = t->doc->charAt(dragPos.page, dragPos.p, true); }
        if (t->selC0 < 0) { t->selP0 = -1; break; }
        t->selP1 = q.page;
        t->selC1 = ch;
        t->ann = {};
        viewInvalidate();
        break;
    }
    case Drag::Shape: dragLast = constrain(x, y);
        if (g_tool == Tool::Measure) { Pos q = posAt(dragLast.x, dragLast.y, dragPos.page); measPage = dragPos.page; measA = dragPos.p; measB = q.p; haveMeasure = moved; }
        viewInvalidate(); break;
    case Drag::Area: dragLast = {x, y}; viewInvalidate(); break;
    case Drag::Pen: if (std::abs(x - penPts.back().x) + std::abs(y - penPts.back().y) >= 2) { penPts.push_back({x, y}); viewInvalidate(); } break;
    case Drag::Erase: erase(x, y); break;
    case Drag::Form: { PdfLock l; Pos q = posAt(x, y, t->doc->focusPage); FORM_OnMouseMove(t->doc->form, t->doc->page(t->doc->focusPage), mods() | FWL_EVENTFLAG_LeftButtonDown, q.p.x, q.p.y); break; }
    case Drag::MoveAnn: case Drag::SizeAnn: {
        if (!moved) break;
        RECT r = rectToScreen(*t, t->ann.page, annStart);
        if (drag == Drag::MoveAnn) OffsetRect(&r, x - dragStart.x, y - dragStart.y);
        else {
            int w = r.right - r.left, h = r.bottom - r.top, nw = std::max(S(10), w + x - (int)dragStart.x), nh = std::max(S(10), h + y - (int)dragStart.y);
            if (t->ann.kind == "image" || t->ann.kind == "text") nh = std::max(1, MulDiv(nw, h, std::max(1, w)));  // giữ tỉ lệ
            r.right = r.left + nw;
            r.bottom = r.top + nh;
        }
        t->ann.rect = screenToRect(t->ann.page, r);
        viewInvalidate();
        break;
    }
    default: break;
    }
}
static void snapshot() {
    Tab* t = tab();
    RECT r{std::min(dragStart.x, dragLast.x), std::min(dragStart.y, dragLast.y), std::max(dragStart.x, dragLast.x), std::max(dragStart.y, dragLast.y)};
    if (r.right - r.left < 4 || r.bottom - r.top < 4) return;
    double k = std::clamp(300.0 / (t->zoom * g_dpi), 1.0, 4.0);  // chép ở độ nét khoảng 300 dpi
    Pixels out;
    out.w = (int)((r.right - r.left) * k);
    out.h = (int)((r.bottom - r.top) * k);
    if ((long long)out.w * out.h > 60000000) return;
    out.px.assign((size_t)out.w * out.h, 0xFFFFFFFF);
    PdfLock l;
    for (int i = 0; i < (int)t->pr.size(); ++i) {
        if (!t->vis[i]) continue;
        int px = (int)std::lround((t->pr[i].l - t->sx - r.left) * k), py = (int)std::lround((t->pr[i].t - t->sy - r.top) * k), pw = (int)(t->pr[i].r * k), ph = (int)(t->pr[i].b * k);
        int x0 = std::max(0, px), y0 = std::max(0, py), x1 = std::min(out.w, px + pw), y1 = std::min(out.h, py + ph);
        if (x0 >= x1 || y0 >= y1) continue;
        Pixels q;
        t->doc->render(i, pw, ph, x0 - px, y0 - py, x1 - x0, y1 - y0, t->rot, PageColors::Normal, false, false, q);
        for (int y = 0; y < q.h; ++y) memcpy(&out.px[(size_t)(y + y0) * out.w + x0], &q.px[(size_t)y * q.w], (size_t)q.w * 4);
    }
    setClipImage(out);
    status(T(L"Đã chép ảnh vùng chọn vào clipboard.", L"The selected area was copied as an image."));
}
static void lUp(int x, int y) {
    Tab* t = tab();
    Drag d = drag;
    drag = Drag::None;
    KillTimer(hView, 1);
    if (GetCapture() == hView) ReleaseCapture();
    if (!t || d == Drag::None) return;
    auto follow = [&] {
        if (moved || !downLink.ok) return;
        if (downLink.page >= 0) viewGoto(downLink.page, 0, true); else openUri(downLink.uri);
    };
    switch (d) {
    case Drag::Pan: follow(); break;
    case Drag::Text:
        if (!moved && t->ann.index < 0) follow();
        if (markTool() && t->selP0 >= 0) viewApplyMark(g_tool == Tool::Highlight ? Mark::Highlight : g_tool == Tool::Underline ? Mark::Underline : g_tool == Tool::Strike ? Mark::Strike : Mark::Squiggly);
        updateUi();
        break;
    case Drag::Area: dragLast = {x, y}; snapshot(); viewSetTool(Tool::Select); break;
    case Drag::Form: { PdfLock l; Pos q = posAt(x, y, t->doc->focusPage); FORM_OnLButtonUp(t->doc->form, t->doc->page(t->doc->focusPage), mods(), q.p.x, q.p.y); updateUi(); break; }
    case Drag::Pen: {
        std::vector<PtD> v;
        for (auto& q : penPts) v.push_back(posAt(q.x, q.y, dragPos.page).p);
        if (v.size() == 1) v.push_back({v[0].x + .1, v[0].y});
        t->doc->addShape(dragPos.page, Shape::Ink, {v}, g_color, g_width);
        edited(dragPos.page);
        break;
    }
    case Drag::Shape: {
        if (g_tool == Tool::Measure) { if (haveMeasure) status(T(L"Khoảng cách: ", L"Distance: ") + measureText()); break; }
        if (!moved) { viewInvalidate(); break; }
        POINT e = constrain(x, y);
        if (g_tool == Tool::Area) {
            // Cắt vùng theo mép trang rồi đổi sang toạ độ trang.
            Affine m = t->doc->unitToPage(dragPos.page, t->rot), iv = m.inverse();
            PtD q = posAt(e.x, e.y, dragPos.page).p, a = iv.map(dragPos.p.x, dragPos.p.y), b = iv.map(q.x, q.y);
            for (double* v : {&a.x, &a.y, &b.x, &b.y}) *v = std::clamp(*v, 0.0, 1.0);
            a = m.map(a.x, a.y);
            b = m.map(b.x, b.y);
            RcD r{std::min(a.x, b.x), std::max(a.y, b.y), std::max(a.x, b.x), std::min(a.y, b.y)};
            if (r.r - r.l > 1 && r.t - r.b > 1) { int i = t->doc->addMark(dragPos.page, Mark::Highlight, {r}, g_markColor, L""); edited(dragPos.page); askName({{dragPos.page, i}}); }
            break;
        }
        Shape s = g_tool == Tool::Rect ? Shape::Rect : g_tool == Tool::Ellipse ? Shape::Ellipse : g_tool == Tool::Line ? Shape::Line : Shape::Arrow;
        int i = t->doc->addShape(dragPos.page, s, {{dragPos.p, posAt(e.x, e.y, dragPos.page).p}}, g_color, g_width);
        edited(dragPos.page);
        askName({{dragPos.page, i}});
        break;
    }
    case Drag::MoveAnn: case Drag::SizeAnn:
        if (moved) {
            int pg = t->ann.page, i = t->ann.index;
            t->doc->moveAnnot(pg, i, t->ann.rect);
            selectAnnot(pg, i);
            edited(pg);
        }
        break;
    default: break;
    }
    viewInvalidate();
}
static void dbl(int x, int y) {
    Tab* t = tab();
    if (!t || g_tool != Tool::Select) { lDown(x, y); return; }
    Pos p = posAt(x, y);
    if (p.page < 0) return;
    PdfLock l;
    if (t->doc->formFieldAt(p.page, p.p) >= 0) { FORM_OnLButtonDoubleClick(t->doc->form, t->doc->page(p.page), mods(), p.p.x, p.p.y); return; }
    int a = t->doc->hitAnnot(p.page, p.p, tol() / 2);
    if (a >= 0) { selectAnnot(p.page, a); viewEditAnnot(); return; }
    int c = t->doc->charAt(p.page, p.p, false), s, n;
    if (c < 0) return;
    t->doc->wordAt(p.page, c, s, n);
    if (n > 0) { t->selP0 = t->selP1 = p.page; t->selC0 = s; t->selC1 = s + n - 1; viewInvalidate(); updateUi(); }
}
static void context(int x, int y) {
    Tab* t = tab();
    if (!t) return;
    Pos p = posAt(x, y);
    if (p.page >= 0 && !viewHasSel()) selectAnnot(p.page, t->doc->hitAnnot(p.page, p.p, tol() / 2));
    std::vector<MenuItem> m;
    if (t->ann.index >= 0 && !viewHasSel()) {
        m = {{C_EDITANNOT, T(L"Sửa nội dung…", L"Edit text…")}, {C_COPY, T(L"Sao chép nội dung", L"Copy text"), false, !t->ann.text.empty()}, {C_DELETE, T(L"Xoá chú thích", L"Delete annotation")}};
    } else {
        bool s = viewHasSel();
        m = {{C_COPY, T(L"Sao chép\tCtrl+C", L"Copy\tCtrl+C"), false, s}, {C_SELALL, T(L"Chọn tất cả\tCtrl+A", L"Select all\tCtrl+A")}, {0, L""},
             {C_TOOL0 + (int)Tool::Highlight, T(L"Tô sáng", L"Highlight"), false, s}, {C_TOOL0 + (int)Tool::Underline, T(L"Gạch chân", L"Underline"), false, s},
             {C_TOOL0 + (int)Tool::Strike, T(L"Gạch ngang", L"Strikethrough"), false, s}, {0, L""},
             {C_TOOL0 + (int)Tool::Hand, T(L"Bàn tay", L"Hand tool"), g_tool == Tool::Hand}, {C_FITW, T(L"Vừa chiều ngang", L"Fit width"), t->fit == 1}, {C_FITP, T(L"Vừa trang", L"Fit page"), t->fit == 2},
             {0, L""}, {C_PRINT, T(L"In…", L"Print…")}, {C_PROPS, T(L"Thông tin tài liệu", L"Document properties")}};
        if (g_full) m.push_back({C_FULL, T(L"Thoát toàn màn hình", L"Exit full screen")});
    }
    if (p.page >= 0) { m.push_back({0, L""}); m.push_back({C_ADDBM, T(L"Thêm bookmark tại đây…", L"Add bookmark here…")}); }
    POINT s{x, y};
    ClientToScreen(hView, &s);
    int c = popup(m, s);
    if (c == C_ADDBM) {
        // Tên gợi ý: đoạn đang chọn, hoặc dòng chữ ngay chỗ bấm.
        double top = p.p.y;
        std::wstring line = t->doc->lineAt(p.page, p.p, &top), sel = viewSelText();
        bookmarkAdd(p.page, top + 6, sel.empty() ? line : sel);
    } else if (c) cmd(c);
}
static void wheel(int delta, bool horz) {
    Tab* t = tab();
    if (!t) return;
    if (GetKeyState(VK_CONTROL) < 0 && !horz) {
        POINT p;
        GetCursorPos(&p);
        ScreenToClient(hView, &p);
        viewZoom(t->zoom * std::pow(1.15, delta / 120.0), &p);
        return;
    }
    if (GetKeyState(VK_SHIFT) < 0) horz = !horz, delta = -delta;
    UINT lines = 3;
    SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0);
    double d = lines == WHEEL_PAGESCROLL ? client().bottom * .9 * delta / 120 : delta / 120.0 * lines * S(32);
    if (horz) { viewScrollTo(t->sx + d, t->sy); return; }
    if (!t->cont) {  // hết trang thì sang trang
        double mx = std::max(0.0, t->H - client().bottom);
        int step = t->two ? 2 : 1;
        if (delta < 0 && t->sy >= mx - 1 && t->cur + step < t->doc->pageCount()) { viewGoto(t->cur + step); return; }
        if (delta > 0 && t->sy <= 0 && t->cur > 0) { viewGoto(std::max(0, t->cur - step)); viewScrollTo(t->sx, 1e9); return; }
    }
    viewScrollTo(t->sx, t->sy - d);
}

// ---------------------------------------------------------------- bàn phím

bool viewFormKey(UINT msg, WPARAM w) {
    Tab* t = tab();
    if (!t || t->doc->focusPage < 0 || GetFocus() != hView) return false;
    PdfLock l;
    Doc& d = *t->doc;
    FPDF_PAGE p = d.page(d.focusPage);
    bool ctrl = GetKeyState(VK_CONTROL) < 0 && GetKeyState(VK_MENU) >= 0;
    if (msg == WM_KEYDOWN) {
        if (w == VK_ESCAPE) { d.killFormFocus(); viewInvalidate(); return true; }
        if (ctrl) {
            auto sel = [&] { std::wstring s(FORM_GetSelectedText(d.form, p, nullptr, 0) / 2 + 1, 0); FORM_GetSelectedText(d.form, p, s.data(), (unsigned long)s.size() * 2); return std::wstring(s.c_str()); };
            switch (w) {
            case 'A': FORM_SelectAllText(d.form, p); return true;
            case 'C': setClipText(sel()); return true;
            case 'X': setClipText(sel()); FORM_ReplaceSelection(d.form, p, (FPDF_WIDESTRING)L""); d.touch(d.focusPage); return true;
            case 'V': FORM_ReplaceSelection(d.form, p, (FPDF_WIDESTRING)getClipText().c_str()); d.touch(d.focusPage); updateUi(); return true;
            case 'Z': if (FORM_CanUndo(d.form, p)) { FORM_Undo(d.form, p); return true; } return false;
            case 'Y': if (FORM_CanRedo(d.form, p)) { FORM_Redo(d.form, p); return true; } return false;
            }
            return false;
        }
        if (w >= VK_F1 && w <= VK_F12) return false;
        bool h = FORM_OnKeyDown(d.form, p, (int)w, mods());
        if (w == VK_DELETE) { d.touch(d.focusPage); updateUi(); }
        return h || w == VK_BACK || w == VK_DELETE || w == VK_LEFT || w == VK_RIGHT || w == VK_UP || w == VK_DOWN || w == VK_HOME || w == VK_END || (w >= '0' && w != VK_PRIOR);
    }
    if (msg == WM_CHAR && !ctrl) {
        FORM_OnChar(d.form, p, (int)w, mods());
        if (w != VK_TAB) d.touch(d.focusPage);
        updateUi();
        return true;
    }
    return false;
}
static void key(WPARAM w) {
    Tab* t = tab();
    if (!t) return;
    double line = S(48), pageH = client().bottom * .9;
    int step = t->two ? 2 : 1;
    bool fits = t->H <= client().bottom + 1;
    switch (w) {
    case VK_DOWN: viewScrollTo(t->sx, t->sy + line); break;
    case VK_UP: viewScrollTo(t->sx, t->sy - line); break;
    case VK_RIGHT: if (t->W <= client().right + 1) viewGoto(t->cur + step); else viewScrollTo(t->sx + line, t->sy); break;
    case VK_LEFT: if (t->W <= client().right + 1) viewGoto(t->cur - step); else viewScrollTo(t->sx - line, t->sy); break;
    case VK_SPACE: if (GetKeyState(VK_SHIFT) < 0) { key(VK_PRIOR); break; } [[fallthrough]];
    case VK_NEXT: if (!t->cont && (fits || t->sy >= t->H - client().bottom - 1)) viewGoto(t->cur + step); else viewScrollTo(t->sx, t->sy + pageH); break;
    case VK_PRIOR: if (!t->cont && (fits || t->sy <= 0)) viewGoto(t->cur - step); else viewScrollTo(t->sx, t->sy - pageH); break;
    case VK_HOME: viewGoto(0); break;
    case VK_END: viewGoto(t->doc->pageCount() - 1); if (t->cont) viewScrollTo(t->sx, 1e12); break;
    case VK_BACK: if (!t->back.empty()) { int p = t->back.back(); t->back.pop_back(); viewGoto(p); } break;
    }
}

static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    int x = GET_X_LPARAM(l), y = GET_Y_LPARAM(l);
    Tab* t = tab();
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: paint(); return 0;
    case WM_SIZE: if (hView) viewLayout(); return 0;
    case WM_LBUTTONDOWN: lDown(x, y); return 0;
    case WM_LBUTTONDBLCLK: dbl(x, y); return 0;
    case WM_MOUSEMOVE: mMove(x, y); return 0;
    case WM_LBUTTONUP: lUp(x, y); return 0;
    case WM_MBUTTONDOWN: if (t && drag == Drag::None) { SetCapture(h); drag = Drag::Pan; downLink = {}; dragStart = {x, y}; dragSx = t->sx; dragSy = t->sy; } return 0;
    case WM_MBUTTONUP: if (drag == Drag::Pan) { drag = Drag::None; ReleaseCapture(); } return 0;
    case WM_CAPTURECHANGED: drag = Drag::None; KillTimer(h, 1); return 0;
    case WM_RBUTTONUP: context(x, y); return 0;
    case WM_MOUSEWHEEL: wheel(GET_WHEEL_DELTA_WPARAM(w), false); return 0;
    case WM_MOUSEHWHEEL: wheel(GET_WHEEL_DELTA_WPARAM(w), true); return 0;
    case WM_SETCURSOR: if (LOWORD(l) == HTCLIENT && (HWND)w == h) return TRUE; break;
    case WM_KEYDOWN: if (!viewFormKey(m, w)) key(w); return 0;
    case WM_CHAR: viewFormKey(m, w); return 0;
    case WM_GETDLGCODE: return DLGC_WANTALLKEYS;
    case WM_APP_LOSTEDIT: if (hEdit && GetFocus() != hEdit) viewCommitText(); return 0;
    case WM_CTLCOLOREDIT: SetTextColor((HDC)w, editColor); SetBkColor((HDC)w, RGB(255, 255, 255)); return (LRESULT)GetStockObject(WHITE_BRUSH);
    case WM_APP_TILE: viewTileDone((TileDone*)l); return 0;
    case WM_TIMER:
        if (w == 1 && drag == Drag::Text && t) {
            POINT p;
            GetCursorPos(&p);
            ScreenToClient(h, &p);
            RECT c = client();
            viewScrollTo(t->sx + (p.x < 0 ? p.x : p.x > c.right ? p.x - c.right : 0), t->sy + (p.y < 0 ? p.y : p.y > c.bottom ? p.y - c.bottom : 0));
            mMove(p.x, p.y);
        } else if (w == 2) { KillTimer(h, 2); viewInvalidate(); }
        return 0;
    case WM_VSCROLL: case WM_HSCROLL: {
        if (!t) return 0;
        int bar = m == WM_VSCROLL ? SB_VERT : SB_HORZ;
        SCROLLINFO s{sizeof s, SIF_ALL};
        GetScrollInfo(h, bar, &s);
        double p = s.nPos;
        switch (LOWORD(w)) {
        case SB_LINEUP: p -= S(48); break;
        case SB_LINEDOWN: p += S(48); break;
        case SB_PAGEUP: p -= s.nPage * .9; break;
        case SB_PAGEDOWN: p += s.nPage * .9; break;
        case SB_THUMBTRACK: case SB_THUMBPOSITION: p = s.nTrackPos; break;
        default: return 0;
        }
        if (bar == SB_VERT) viewScrollTo(t->sx, p); else viewScrollTo(p, t->sy);
        return 0;
    }
    }
    return DefWindowProcW(h, m, w, l);
}
void viewRegister() {
    WNDCLASSW c{};
    c.style = CS_DBLCLKS;
    c.lpfnWndProc = proc;
    c.hInstance = g_inst;
    c.lpszClassName = L"MinhPDFView";
    RegisterClassW(&c);
}
