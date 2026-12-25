// Cửa sổ chính: thẻ tài liệu, thanh công cụ, thanh trạng thái và các lệnh.
#include "app.h"
#include <windowsx.h>
#include <commdlg.h>
#include <sapi.h>
#include <shellapi.h>
#include <shlwapi.h>
#include <shlobj.h>
#include <uxtheme.h>
#include <algorithm>
#include <cmath>

HWND hMain, hTop, hSide, hView, hStat;
std::vector<Recent> recents;
static int ribbon = 0;
static bool ribbonOpen = true, autoUpdate = true, printFit = true, downloading = false;
static HWND hPage;
static std::wstring statusText, pendingInstaller;
static HACCEL accel;
static ISpVoice* voice = nullptr;
static int speakPage = -1;
static std::map<int, std::pair<TimerCallback, Doc*>> formTimers;

// ---------------------------------------------------------------- dữ liệu thanh công cụ

struct Item { int cmd, ic; const wchar_t *vi, *en, *tip; };
static const Item kSep{0, IC_none, nullptr, nullptr, nullptr};
#define TL(t) (C_TOOL0 + (int)Tool::t)
static const std::vector<Item> kTabs[] = {
    {{C_OPEN, IC_folder_open, L"Mở", L"Open", L"Ctrl+O"}, {C_SAVE, IC_save, L"Lưu", L"Save", L"Ctrl+S"}, {C_PRINT, IC_printer, L"In", L"Print", L"Ctrl+P"}, kSep,
     {C_UNDO, IC_undo_2, L"Hoàn tác", L"Undo", L"Ctrl+Z"}, {C_REDO, IC_redo_2, L"Làm lại", L"Redo", L"Ctrl+Y"}, kSep,
     {TL(Select), IC_mouse_pointer_2, L"Chọn", L"Select", L"V"}, {TL(Hand), IC_hand, L"Bàn tay", L"Hand", L"H"}, {TL(Snapshot), IC_scan, L"Chụp vùng", L"Snapshot", nullptr}, {C_FIND, IC_search, L"Tìm", L"Find", L"Ctrl+F"}, kSep,
     {TL(Highlight), IC_highlighter, L"Tô sáng", L"Highlight", nullptr}, {TL(Note), IC_message_square_text, L"Ghi chú", L"Note", nullptr}, {TL(Text), IC_type, L"Thêm chữ", L"Add text", nullptr}, {C_SIGN, IC_signature, L"Chữ ký", L"Sign", nullptr}, kSep,
     {C_FITW, IC_move_horizontal, L"Vừa ngang", L"Fit width", L"Ctrl+2"}, {C_FITP, IC_file, L"Vừa trang", L"Fit page", L"Ctrl+0"}},
    {{TL(Select), IC_mouse_pointer_2, L"Chọn", L"Select", L"V"}, kSep,
     {TL(Highlight), IC_highlighter, L"Tô sáng", L"Highlight", nullptr}, {TL(Area), IC_square_dashed, L"Tô vùng", L"Area", nullptr}, {TL(Underline), IC_underline, L"Gạch chân", L"Underline", nullptr}, {TL(Strike), IC_strikethrough, L"Gạch ngang", L"Strike", nullptr}, {TL(Squiggly), IC_spell_check, L"Gạch sóng", L"Squiggly", nullptr}, kSep,
     {TL(Note), IC_message_square_text, L"Ghi chú", L"Note", nullptr}, {TL(Text), IC_type, L"Thêm chữ", L"Add text", nullptr}, {TL(Pen), IC_pencil, L"Bút vẽ", L"Pen", nullptr}, {TL(Eraser), IC_eraser, L"Tẩy", L"Eraser", nullptr}, kSep,
     {TL(Rect), IC_square, L"Chữ nhật", L"Rectangle", nullptr}, {TL(Ellipse), IC_circle, L"Elip", L"Ellipse", nullptr}, {TL(Line), IC_slash, L"Đường", L"Line", nullptr}, {TL(Arrow), IC_move_up_right, L"Mũi tên", L"Arrow", nullptr}, {TL(Image), IC_image, L"Ảnh", L"Image", nullptr}, {C_SIGN, IC_signature, L"Chữ ký", L"Sign", nullptr}, kSep,
     {C_COLOR0, IC_none, nullptr, nullptr, nullptr}, {C_WIDTH, IC_minus, L"Độ dày", L"Width", nullptr}, {C_FONTSIZE, IC_type, L"Cỡ chữ", L"Font size", nullptr}},
    {{C_ROTL, IC_rotate_ccw, L"Xoay trái", L"Rotate left", nullptr}, {C_ROTR, IC_rotate_cw, L"Xoay phải", L"Rotate right", nullptr}, {C_ROTPAGES, IC_refresh_cw, L"Xoay trang…", L"Rotate pages…", nullptr}, {C_DELPAGES, IC_trash_2, L"Xoá trang", L"Delete", nullptr}, kSep,
     {C_INSBLANK, IC_file_plus_2, L"Trang trắng", L"Blank page", nullptr}, {C_INSFILE, IC_file_input, L"Chèn PDF", L"Insert PDF", nullptr}, {C_INSIMG, IC_image, L"Chèn ảnh", L"Insert image", nullptr}, kSep,
     {C_EXTRACT, IC_file_output, L"Trích trang", L"Extract", nullptr}, {C_SPLIT, IC_split, L"Tách file", L"Split", nullptr}, {C_SPLITN, IC_layers, L"Chia đều", L"Split evenly", nullptr}, kSep,
     {C_MERGE, IC_combine, L"Ghép PDF", L"Merge", nullptr}, {C_IMG2PDF, IC_images, L"Scan sang PDF", L"Scan to PDF", nullptr}, {C_OCR, IC_scan_text, L"Nhận dạng chữ", L"Recognize text", nullptr}, {C_OUTLINE, IC_list_tree, L"Tạo bookmark", L"Bookmarks", nullptr}},
    {{C_FITW, IC_move_horizontal, L"Vừa ngang", L"Fit width", L"Ctrl+2"}, {C_FITP, IC_file, L"Vừa trang", L"Fit page", L"Ctrl+0"}, {C_ACTUAL, IC_maximize, L"100%", L"100%", L"Ctrl+1"}, kSep,
     {C_CONT, IC_scroll_text, L"Cuộn liền", L"Continuous", nullptr}, {C_TWOUP, IC_book_open, L"Hai trang", L"Two pages", nullptr}, {C_VIEWROT, IC_rotate_cw, L"Xoay khung", L"Rotate view", nullptr}, kSep,
     {C_NIGHT, IC_moon, L"Trang tối", L"Dark pages", nullptr}, {C_SEPIA, IC_coffee, L"Màu giấy", L"Sepia", nullptr}, {C_DARKUI, IC_palette, L"Giao diện tối", L"Dark theme", nullptr}, kSep,
     {C_SIDEBAR, IC_panel_left, L"Thanh bên", L"Sidebar", L"Ctrl+B"}, {C_FULL, IC_expand, L"Toàn màn hình", L"Full screen", L"F11"}},
    {{C_READ, IC_volume_2, L"Đọc to", L"Read aloud", nullptr}, {TL(Measure), IC_ruler, L"Đo", L"Measure", nullptr}, kSep,
     {C_EXPIMG, IC_images, L"Xuất ảnh", L"Export images", nullptr}, {C_EXPTXT, IC_file_text, L"Xuất chữ", L"Export text", nullptr}, {C_ATTACH, IC_paperclip, L"Đính kèm", L"Attachments", nullptr}, kSep,
     {C_FLATTEN, IC_layers, L"Làm phẳng", L"Flatten", nullptr}, {C_UNLOCK, IC_lock_open, L"Bỏ mật khẩu", L"Unlock", nullptr}, {C_PROPS, IC_info, L"Thông tin", L"Properties", L"Ctrl+D"}, kSep,
     {C_SETTINGS, IC_settings, L"Cài đặt", L"Settings", nullptr}, {C_UPDATE, IC_refresh_cw, L"Cập nhật", L"Update", nullptr}}};
static const wchar_t* kTabNames[][2] = {{L"Trang chủ", L"Home"}, {L"Chú thích", L"Comment"}, {L"Trang", L"Pages"}, {L"Xem", L"View"}, {L"Công cụ", L"Tools"}};
static const COLORREF kColors[] = {RGB(255, 224, 70), RGB(140, 220, 130), RGB(130, 200, 250), RGB(250, 160, 200), RGB(220, 38, 38), RGB(29, 91, 214), RGB(22, 130, 60), RGB(24, 24, 27)};

struct Box { RECT r; int id; std::wstring tip; };
static std::vector<Box> topBoxes, statBoxes;
static int topHot = -1, statHot = -1;
enum { B_TAB = 5000, B_CLOSE = 6000, B_RIB = 7000, B_ZOOM = 7100, B_SLIDER };

static int hTabs() { return S(36); }
static int hRib() { return S(32); }
static int hBody() { return ribbonOpen ? S(62) : 0; }

static bool checked(int c) {
    Tab* t = tab();
    if (c >= C_TOOL0 && c < C_COLOR0) return t && c - C_TOOL0 == (int)g_tool;
    switch (c) {
    case C_FITW: return t && t->fit == 1;
    case C_FITP: return t && t->fit == 2;
    case C_CONT: return t && t->cont;
    case C_TWOUP: return t && t->two;
    case C_NIGHT: return g_pageColors == PageColors::Night;
    case C_SEPIA: return g_pageColors == PageColors::Sepia;
    case C_DARKUI: return g_dark;
    case C_SIDEBAR: return g_sidePanel >= 0;
    case C_READ: return speakPage >= 0;
    case C_OCR: return ocrBusy();
    }
    return false;
}
static bool enabled(int c) {
    Tab* t = tab();
    switch (c) {
    case C_OPEN: case C_MERGE: case C_IMG2PDF: case C_NIGHT: case C_SEPIA: case C_DARKUI: case C_SIDEBAR: case C_SETTINGS: case C_UPDATE: case C_COLOR0: case C_WIDTH: case C_FONTSIZE: case C_FULL: return true;
    case C_SAVE: return t && (t->doc->modified() || t->doc->path.empty());
    case C_UNDO: return t && t->doc->canUndo();
    case C_REDO: return t && t->doc->canRedo();
    }
    return t != nullptr;
}

static void paintTop() {
    BackBuffer b(hTop);
    HDC dc = b.dc;
    topBoxes.clear();
    auto add = [&](RECT r, int id, std::wstring tp = L"") { topBoxes.push_back({r, id, tp}); return topHot == id; };
    // Thẻ tài liệu
    fill(dc, {0, 0, b.rc.right, hTabs()}, th.bg);
    int n = (int)tabs.size(), avail = b.rc.right - S(56), tw = n ? std::clamp(avail / n, S(60), S(210)) : 0, x = S(6);
    for (int i = 0; i < n; ++i, x += tw) {
        RECT r{x, S(5), x + tw - S(3), hTabs()};
        Doc& d = *tabs[i]->doc;
        bool cur = i == curTab, h = add(r, B_TAB + i, d.path.empty() ? d.title : d.path);
        if (cur || h) roundRect(dc, {r.left, r.top, r.right, r.bottom + S(8)}, S(7), cur ? th.bar : th.hover);
        if (cur) fill(dc, {r.left + S(8), r.top, r.right - S(8), r.top + S(2)}, th.accent);
        text(dc, (d.modified() ? L"● " : L"") + d.title, {r.left + S(11), r.top, r.right - S(26), r.bottom}, cur ? th.text : th.dim);
        RECT c{r.right - S(25), r.top + S(6), r.right - S(5), r.top + S(26)};
        if (add(c, B_CLOSE + i, T(L"Đóng (Ctrl+W)", L"Close (Ctrl+W)"))) roundRect(dc, c, S(4), th.active);
        icon(dc, IC_x, c.left + S(4), c.top + S(4), S(12), th.dim);
    }
    RECT p{x + S(2), S(7), x + S(28), S(33)};
    if (add(p, C_OPEN, T(L"Mở file (Ctrl+O)", L"Open (Ctrl+O)"))) roundRect(dc, p, S(5), th.hover);
    icon(dc, IC_plus, p.left + S(5), p.top + S(5), S(16), th.dim);
    // Tên nhóm công cụ
    int y = hTabs();
    fill(dc, {0, y, b.rc.right, b.rc.bottom}, th.bar);
    x = S(8);
    {
        const wchar_t* s = T(L"Tệp", L"File");
        int w = textWidth(s, F_BOLD) + S(26);
        RECT r{x, y + S(4), x + w, y + hRib() - S(2)};
        roundRect(dc, r, S(5), th.accent, add(r, C_FILEMENU) ? 220 : 255);
        text(dc, s, r, th.accentText, F_BOLD, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        x += w + S(6);
    }
    for (int i = 0; i < 5; ++i) {
        const wchar_t* s = T(kTabNames[i][0], kTabNames[i][1]);
        int w = textWidth(s, F_BOLD) + S(22);
        RECT r{x, y + S(4), x + w, y + hRib() - S(2)};
        bool cur = i == ribbon && ribbonOpen;
        if (add(r, B_RIB + i)) roundRect(dc, r, S(5), th.hover);
        text(dc, s, r, cur ? th.accent : th.text, cur ? F_BOLD : F_UI, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        if (cur) fill(dc, {r.left + S(10), r.bottom, r.right - S(10), r.bottom + S(2)}, th.accent);
        x += w;
    }
    // Các nút
    if (ribbonOpen) {
        y += hRib();
        auto width = [&](const Item& it, bool lab) {
            if (!it.cmd) return S(11);
            if (it.cmd == C_COLOR0) return S(112);
            return lab ? std::max(S(50), textWidth(T(it.vi, it.en), F_SMALL) + S(12)) : S(38);
        };
        int total = S(12);
        for (auto& it : kTabs[ribbon]) total += width(it, true);
        bool lab = total <= b.rc.right;
        x = S(6);
        for (auto& it : kTabs[ribbon]) {
            int w = width(it, lab);
            if (!it.cmd) { fill(dc, {x + S(5), y + S(10), x + S(6), y + S(50)}, th.line); x += w; continue; }
            if (it.cmd == C_COLOR0) {
                bool mk = g_tool == Tool::Highlight || g_tool == Tool::Area || g_tool == Tool::Note;
                for (int i = 0; i < 8; ++i) {
                    RECT r{x + S(4) + i % 4 * S(20), y + S(9) + i / 4 * S(21), 0, 0};
                    r.right = r.left + S(17);
                    r.bottom = r.top + S(17);
                    bool on = kColors[i] == (mk ? g_markColor : g_color);
                    if (add(r, C_COLOR0 + i, T(L"Chọn màu", L"Pick color")) || on) { RECT o{r.left - S(2), r.top - S(2), r.right + S(2), r.bottom + S(2)}; roundRect(dc, o, S(5), CLR_INVALID, 255, on ? th.accent : th.dim); }
                    roundRect(dc, r, S(4), kColors[i]);
                }
                RECT r{x + S(86), y + S(9), x + S(106), y + S(47)};
                if (add(r, C_COLORMORE, T(L"Màu khác…", L"More colors…"))) roundRect(dc, r, S(4), th.hover);
                roundRect(dc, {r.left + S(3), r.top + S(3), r.right - S(3), r.top + S(17)}, S(3), mk ? g_markColor : g_color);
                icon(dc, IC_palette, r.left + S(3), r.top + S(21), S(14), th.dim);
                x += w;
                continue;
            }
            RECT r{x + 1, y + S(4), x + w - 1, y + S(58)};
            bool en = enabled(it.cmd), on = checked(it.cmd);
            std::wstring name = T(it.vi, it.en), tp = lab && !it.tip ? L"" : name + (it.tip ? std::wstring(L" (") + it.tip + L")" : L"");
            if (it.cmd == C_WIDTH) tp = name + L": " + pretty(g_width, g_width < 1 ? 1 : 0) + L" pt";
            if (it.cmd == C_FONTSIZE) tp = name + L": " + pretty(g_fontSize) + L" pt";
            bool h = add(r, it.cmd, tp);
            if (on || (h && en)) roundRect(dc, r, S(6), on ? th.active : th.hover);
            COLORREF c = !en ? th.line : on ? th.accent : th.text;
            int is = S(21), ix = (r.left + r.right - is) / 2, iy = lab ? r.top + S(7) : r.top + S(16);
            if (it.cmd == C_WIDTH) { int k = std::max(1, S(g_width)); fill(dc, {ix, iy + is / 2 - k / 2, ix + is, iy + is / 2 - k / 2 + k}, c); }
            else if (it.cmd == C_FONTSIZE) text(dc, pretty(g_fontSize), {r.left, iy, r.right, iy + is}, c, F_BOLD, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            else icon(dc, it.cmd == C_NIGHT && g_pageColors == PageColors::Night ? IC_sun : it.ic, ix, iy, is, c);
            if (lab) text(dc, name, {r.left, r.top + S(32), r.right, r.bottom - S(3)}, !en ? (g_dark ? th.line : RGB(176, 182, 192)) : on ? th.accent : th.dim, F_SMALL, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            x += w;
        }
    }
    fill(dc, {0, b.rc.bottom - 1, b.rc.right, b.rc.bottom}, th.line);
}

static RECT sliderRect() {
    RECT r;
    GetClientRect(hStat, &r);
    return {r.right - S(212), 0, r.right - S(92), r.bottom};
}
static double sliderPos(double z) { return std::clamp(std::log(z / .1) / std::log(160.0), 0.0, 1.0); }  // 10%..1600%
struct JobBar { int id; std::wstring text; double frac; };
static std::vector<JobBar> jobs;
static void paintStat() {
    BackBuffer b(hStat);
    HDC dc = b.dc;
    statBoxes.clear();
    fill(dc, b.rc, th.bar);
    fill(dc, {0, 0, b.rc.right, 1}, th.line);
    Tab* t = tab();
    auto btn = [&](int x, int id, int ic, const wchar_t* tp, bool on = false) {
        RECT r{x, S(3), x + S(26), b.rc.bottom - S(3)};
        statBoxes.push_back({r, id, tp});
        if (on || statHot == id) roundRect(dc, r, S(5), on ? th.active : th.hover);
        icon(dc, ic, x + S(5), (b.rc.bottom - S(16)) / 2, S(16), on ? th.accent : th.dim);
    };
    RECT s{S(12), 0, b.rc.right / 2 - S(110), b.rc.bottom};
    std::wstring note = statusText;
    if (!jobs.empty()) {
        const JobBar& j = jobs.front();
        if (note.empty()) note = j.text;
        if (j.id == C_OCR) { btn(s.right - S(26), C_OCR, IC_x, T(L"Dừng", L"Stop")); s.right -= S(30); }
        const int my = b.rc.bottom / 2;
        if (j.frac > 0) text(dc, std::to_wstring((int)(j.frac * 100)) + L"%", {s.right - S(36), 0, s.right, b.rc.bottom}, th.text, F_SMALL, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        drawBar(dc, {s.right - S(140), my - S(3), s.right - S(40), my + S(4)}, j.frac > 0 ? j.frac : -1);
        s.right -= S(148);
    }
    if (!t) { text(dc, note.empty() ? std::wstring(APP_NAME L" " MP_VERSION_W) : note, s, th.dim, F_SMALL); return; }
    int c = b.rc.right / 2;
    btn(c - S(88), C_PREVPAGE, IC_chevron_left, T(L"Trang trước", L"Previous page"));
    roundRect(dc, {c - S(58), S(4), c - S(6), b.rc.bottom - S(4)}, S(4), th.field, 255, th.line);
    text(dc, L"/ " + std::to_wstring(t->doc->pageCount()), {c, 0, c + S(60), b.rc.bottom}, th.dim);
    btn(c + S(56), C_NEXTPAGE, IC_chevron_right, T(L"Trang sau", L"Next page"));
    PtD z = t->doc->pageSize(t->cur);
    text(dc, note.empty() ? pretty(z.x * 25.4 / 72) + L" × " + pretty(z.y * 25.4 / 72) + L" mm" : note, s, th.dim, F_SMALL);
    int r = b.rc.right;
    if (r > S(760)) {
        btn(r - S(330), C_CONT, IC_scroll_text, T(L"Cuộn liền", L"Continuous"), t->cont);
        btn(r - S(302), C_TWOUP, IC_book_open, T(L"Hai trang", L"Two pages"), t->two);
        btn(r - S(274), C_FITW, IC_move_horizontal, T(L"Vừa chiều ngang", L"Fit width"), t->fit == 1);
    }
    btn(r - S(242), C_ZOOMOUT, IC_minus, T(L"Thu nhỏ", L"Zoom out"));
    RECT sl = sliderRect();
    int my = b.rc.bottom / 2, kx = sl.left + (int)((sl.right - sl.left) * sliderPos(t->zoom));
    fill(dc, {sl.left, my - 1, sl.right, my + 1}, th.line);
    roundRect(dc, {kx - S(6), my - S(6), kx + S(6), my + S(6)}, S(6), th.accent);
    statBoxes.push_back({{sl.left - S(4), 0, sl.right + S(4), b.rc.bottom}, B_SLIDER, L""});
    btn(r - S(86), C_ZOOMIN, IC_plus, T(L"Phóng to", L"Zoom in"));
    RECT zr{r - S(60), S(3), r - S(4), b.rc.bottom - S(3)};
    statBoxes.push_back({zr, B_ZOOM, T(L"Chọn mức zoom", L"Choose zoom")});
    if (statHot == B_ZOOM) roundRect(dc, zr, S(5), th.hover);
    text(dc, pretty(t->zoom * 100) + L"%", zr, th.text, F_UI, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
}

// Việc chạy nền (nhận dạng chữ, tải bản cập nhật) hiện ở thanh trạng thái kèm phần trăm.
void statusJob(int id, const std::wstring& s, double frac) {
    std::erase_if(jobs, [&](const JobBar& j) { return j.id == id; });
    if (!s.empty()) { jobs.push_back({id, s, frac}); SetTimer(hMain, 6, 80, nullptr); }
    InvalidateRect(hStat, nullptr, FALSE);
}
void status(const std::wstring& s) { statusText = s; InvalidateRect(hStat, nullptr, FALSE); if (!s.empty()) SetTimer(hMain, 3, 8000, nullptr); }
void updateUi() {
    InvalidateRect(hTop, nullptr, FALSE);
    InvalidateRect(hStat, nullptr, FALSE);
    if (g_sidePanel == 4) InvalidateRect(hAsk, nullptr, FALSE);
    Tab* t = tab();
    ShowWindow(hPage, t ? SW_SHOWNA : SW_HIDE);
    if (t && GetFocus() != hPage) {
        std::wstring s = std::to_wstring(t->doc->pageCount() ? t->cur + 1 : 0);
        wchar_t b[16];
        GetWindowTextW(hPage, b, 16);
        if (s != b) SetWindowTextW(hPage, s.c_str());
    }
    std::wstring ti = t ? (t->doc->modified() ? L"● " : L"") + t->doc->title + L" - " APP_NAME : APP_NAME;
    wchar_t cur[1024];
    GetWindowTextW(hMain, cur, 1024);
    if (ti != cur) SetWindowTextW(hMain, ti.c_str());
}
void layoutMain() {
    RECT r;
    GetClientRect(hMain, &r);
    if (r.right <= 0) return;
    int top = g_full ? 0 : hTabs() + hRib() + hBody(), st = g_full ? 0 : S(30), sw = g_full ? 0 : g_sidePanel == 4 ? S(std::max(g_sideWidth, 340)) : g_sidePanel >= 0 ? S(g_sideWidth) : S(43);
    sw = std::min(sw, (int)r.right / 2);
    ShowWindow(hTop, g_full ? SW_HIDE : SW_SHOWNA);
    ShowWindow(hStat, g_full ? SW_HIDE : SW_SHOWNA);
    ShowWindow(hSide, g_full ? SW_HIDE : SW_SHOWNA);
    HDWP d = BeginDeferWindowPos(4);
    auto put = [&](HWND h, int x, int y, int w, int hh) { d = DeferWindowPos(d, h, nullptr, x, y, std::max(0, w), std::max(0, hh), SWP_NOZORDER | SWP_NOACTIVATE); };
    put(hTop, 0, 0, r.right, top);
    put(hStat, 0, r.bottom - st, r.right, st);
    put(hSide, 0, top, sw, r.bottom - top - st);
    put(hView, sw, top, r.right - sw, r.bottom - top - st);
    EndDeferWindowPos(d);
    MoveWindow(hPage, r.right / 2 - S(54), S(8), S(44), S(16), TRUE);
    InvalidateRect(hTop, nullptr, FALSE);
    InvalidateRect(hStat, nullptr, FALSE);
}
static void applyTheme() {
    setTheme(g_dark);
    themeWindow(hMain);
    for (HWND h : {hView, hSide}) SetWindowTheme(h, g_dark ? L"DarkMode_Explorer" : L"Explorer", nullptr);
    askTheme();
    RedrawWindow(hMain, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_FRAME);
}

// ---------------------------------------------------------------- tài liệu

static void saveRecents() {
    for (int i = 0; i < 15; ++i) {
        std::wstring v;
        if (i < (int)recents.size()) v = std::to_wstring(recents[i].page) + L"|" + std::to_wstring((int)(recents[i].zoom * 1000)) + L"|" + std::to_wstring(recents[i].fit) + L"|" + recents[i].path;
        regSet((L"Recent" + std::to_wstring(i)).c_str(), v);
    }
}
static void loadRecents() {
    for (int i = 0; i < 15; ++i) {
        std::wstring v = regStr((L"Recent" + std::to_wstring(i)).c_str());
        Recent r;
        int z = 1000, n = 0;
        if (swscanf(v.c_str(), L"%d|%d|%d|%n", &r.page, &z, &r.fit, &n) < 3 || !n || (size_t)n >= v.size()) continue;
        r.zoom = std::clamp(z / 1000.0, .1, 64.0);
        r.path = v.substr(n);
        recents.push_back(r);
    }
}
static void remember(Tab& t) {
    if (t.doc->path.empty()) return;
    std::erase_if(recents, [&](const Recent& r) { return !_wcsicmp(r.path.c_str(), t.doc->path.c_str()); });
    recents.insert(recents.begin(), {t.doc->path, t.cur, t.zoom, t.fit});
    if (recents.size() > 15) recents.resize(15);
    saveRecents();
}
static void stopSpeech() {
    if (voice) voice->Speak(nullptr, SPF_PURGEBEFORESPEAK | SPF_ASYNC, nullptr);
    speakPage = -1;
}
static void selectTab(int i) {
    viewCommitText();
    if (Tab* t = tab()) t->doc->killFormFocus();
    if (i != curTab) stopSpeech();
    curTab = std::clamp(i, -1, (int)tabs.size() - 1);
    statusText.clear();
    viewLayout();
    sideDocChanged();
    if (g_sidePanel == 0) sideCurPage();
    updateUi();
}
static void hook(std::shared_ptr<Doc> d) {
    Doc* p = d.get();
    d->onInvalidate = [p](int) { if (Tab* t = tab(); t && t->doc.get() == p) { viewInvalidate(); if (g_sidePanel == 0) InvalidateRect(hSide, nullptr, FALSE); } };
    d->onCursor = [](int) {};
    d->onSetTimer = [p](int ms, TimerCallback cb) {
        static int next = 100;
        int id = next++;
        formTimers[id] = {cb, p};
        SetTimer(hMain, id, std::max(10, ms), nullptr);
        return id;
    };
    d->onKillTimer = [](int id) { KillTimer(hMain, id); formTimers.erase(id); };
    d->onGotoPage = [](int pg) { viewGoto(pg, 0, true); };
    d->onUri = [](const std::string& u) { openUri(u); };
}
static Tab* addTab(std::shared_ptr<Doc> d) {
    hook(d);
    auto t = std::make_unique<Tab>();
    t->doc = d;
    t->cont = regInt(L"Continuous", 1);
    t->two = regInt(L"TwoUp", 0);
    t->fit = std::clamp(regInt(L"Fit", 1), 1, 2);
    tabs.push_back(std::move(t));
    return tabs.back().get();
}
// Mở file, hỏi mật khẩu nếu cần. Trả null nếu huỷ hoặc lỗi (đã báo).
static std::shared_ptr<Doc> loadDoc(const std::wstring& p) {
    auto d = std::make_shared<Doc>();
    std::string pw;
    for (bool again = false;; again = true) {
        OpenResult r;
        { Progress pr(T(L"Đang mở file", L"Opening")); pr.step(0, 1, p.substr(p.find_last_of(L"\\/") + 1)); report(-1); r = d->open(p, pw); }
        if (r == OpenResult::Ok) return d;
        if (r == OpenResult::Failed) {
            message(GetFileAttributesW(p.c_str()) == INVALID_FILE_ATTRIBUTES ? T(L"Không tìm thấy file:\n", L"File not found:\n") + p : T(L"Không mở được file này. File có thể bị hỏng hoặc không phải PDF:\n", L"This file cannot be opened. It may be damaged or not a PDF:\n") + p, MB_ICONERROR);
            return nullptr;
        }
        std::vector<Field> f{{Field::Pass, again ? T(L"Mật khẩu chưa đúng. Hãy nhập lại:", L"Wrong password. Try again:") : T(L"File này có mật khẩu:", L"This file needs a password:"), L""}};
        if (!form(hMain, p.substr(p.find_last_of(L"\\/") + 1), f, T(L"Mở", L"Open"))) return nullptr;
        pw = utf16to8(f[0].value);
    }
}
void openPath(const std::wstring& in) {
    wchar_t full[4096];
    std::wstring p = GetFullPathNameW(in.c_str(), 4096, full, nullptr) ? full : in;
    for (size_t i = 0; i < tabs.size(); ++i)
        if (!_wcsicmp(tabs[i]->doc->path.c_str(), p.c_str())) { selectTab((int)i); return; }
    auto d = loadDoc(p);
    if (!d) {
        if (GetFileAttributesW(p.c_str()) == INVALID_FILE_ATTRIBUTES) { std::erase_if(recents, [&](const Recent& r) { return !_wcsicmp(r.path.c_str(), p.c_str()); }); saveRecents(); viewInvalidate(); }
        return;
    }
    Tab* t = addTab(d);
    int page = 0;
    for (auto& r : recents)
        if (!_wcsicmp(r.path.c_str(), p.c_str())) { page = r.page; t->fit = r.fit; if (!r.fit) t->zoom = r.zoom; }
    remember(*t);
    t->cur = page;
    selectTab((int)tabs.size() - 1);
    viewGoto(page);
    SetFocus(hView);
}
static void openNew(std::shared_ptr<Doc> d, const std::wstring& title) {
    d->title = title;
    addTab(d);
    selectTab((int)tabs.size() - 1);
    viewGoto(0);
}
static bool saveDoc(Doc& d, const std::wstring& p, bool removeSecurity, std::wstring* e) {
    Progress pr(T(L"Đang lưu", L"Saving"));
    pr.step(0, 1, p.substr(p.find_last_of(L"\\/") + 1));
    report(-1);
    return d.saveTo(p, removeSecurity, e);
}
static bool saveTab(Tab& t, bool as) {
    viewCommitText();
    std::wstring p = t.doc->path;
    if (as || p.empty()) {
        std::wstring n = p.empty() ? t.doc->title : p;
        if (n.size() < 4 || _wcsicmp(n.c_str() + n.size() - 4, L".pdf")) n += L".pdf";
        p = pickSave(n, L"PDF (*.pdf)\0*.pdf\0", L"pdf");
        if (p.empty()) return false;
        for (auto& o : tabs)
            if (o.get() != &t && !_wcsicmp(o->doc->path.c_str(), p.c_str())) { message(T(L"File đó đang mở ở thẻ khác. Hãy chọn tên khác.", L"That file is open in another tab. Choose another name."), MB_ICONWARNING); return false; }
    }
    std::wstring e;
    if (!saveDoc(*t.doc, p, false, &e)) {
        message(T(L"Không lưu được file. Các thay đổi vẫn còn, bạn có thể lưu với tên khác.\n", L"Could not save. Your changes are kept; try another name.\n") + e, MB_ICONERROR);
        return false;
    }
    remember(t);
    status(T(L"Đã lưu.", L"Saved."));
    updateUi();
    return true;
}
static bool closeTab(int i) {
    if (i < 0 || i >= (int)tabs.size()) return true;
    viewCommitText();
    tabs[i]->doc->killFormFocus();
    if (tabs[i]->doc->modified()) {
        if (i != curTab) selectTab(i);
        int r = message(T(L"Lưu thay đổi của \"", L"Save changes to \"") + tabs[i]->doc->title + L"\"?", MB_YESNOCANCEL | MB_ICONQUESTION);
        if (r == IDCANCEL || (r == IDYES && !saveTab(*tabs[i], false))) return false;
    }
    if (i == curTab) stopSpeech();
    remember(*tabs[i]);
    auto d = tabs[i]->doc;
    d->closed = true;
    rendererWant({}, {});
    rendererCancelScan(ScanJob::Search, d.get());
    rendererCancelScan(ScanJob::Comments, d.get());
    std::erase_if(formTimers, [&](auto& p) { if (p.second.second != d.get()) return false; KillTimer(hMain, p.first); return true; });
    viewForget(d.get());
    d->onInvalidate = nullptr;
    int cur = curTab;
    curTab = -1;
    tabs.erase(tabs.begin() + i);
    selectTab(cur > i || cur >= (int)tabs.size() ? cur - 1 : cur);
    return true;
}
static bool closeAll() {
    while (!tabs.empty()) if (!closeTab((int)tabs.size() - 1)) return false;
    return true;
}
void openUri(const std::string& u) {
    std::wstring w = utf8to16(u), l = w;
    for (auto& c : l) c = towlower(c);
    if (l.rfind(L"http://", 0) && l.rfind(L"https://", 0) && l.rfind(L"mailto:", 0)) { message(T(L"Liên kết này không được hỗ trợ:\n", L"This link type is not supported:\n") + w, MB_ICONWARNING); return; }
    if (message(T(L"Mở liên kết này bằng trình duyệt?\n", L"Open this link in your browser?\n") + w, MB_OKCANCEL | MB_ICONQUESTION) == IDOK) ShellExecuteW(hMain, L"open", w.c_str(), nullptr, nullptr, SW_SHOW);
}

// ---------------------------------------------------------------- lệnh trên trang

std::vector<int> targetPages() {
    Tab* t = tab();
    if (!t) return {};
    if (g_sidePanel == 0 && !t->thumbSel.empty() && t->thumbSel.count(t->thumbAnchor)) return {t->thumbSel.begin(), t->thumbSel.end()};
    return {t->cur};
}
static std::wstring rangeStr(const std::vector<int>& v) {
    std::wstring s;
    for (size_t i = 0; i < v.size();) {
        size_t j = i;
        while (j + 1 < v.size() && v[j + 1] == v[j] + 1) ++j;
        if (!s.empty()) s += L", ";
        s += std::to_wstring(v[i] + 1);
        if (j > i) s += L"-" + std::to_wstring(v[j] + 1);
        i = j + 1;
    }
    return s;
}
static bool askRange(const std::wstring& title, const std::wstring& def, std::vector<int>& out, const std::wstring& ok, std::vector<Field> more = {}, std::vector<Field>* res = nullptr) {
    Tab* t = tab();
    std::vector<Field> f{{Field::Edit, T(L"Trang (ví dụ 1-3, 5):", L"Pages (e.g. 1-3, 5):"), def}};
    f.insert(f.end(), more.begin(), more.end());
    while (form(hMain, title, f, ok)) {
        if (parsePageRange(f[0].value, t->doc->pageCount(), out)) { if (res) *res = f; return true; }
        message(T(L"Dải trang không hợp lệ. Tài liệu có ", L"Invalid page range. The document has ") + std::to_wstring(t->doc->pageCount()) + T(L" trang.", L" pages."), MB_ICONWARNING);
    }
    return false;
}
static void pagesChanged(int go) {
    Tab* t = tab();
    t->thumbSel.clear();
    t->ann = {};
    t->selP0 = -1;
    t->hits.clear();
    t->hit = -1;
    t->needle.clear();
    t->outlineLoaded = false;
    t->back.clear();
    if (go >= 0) t->cur = go;
    viewLayout(false);
    if (go >= 0) viewGoto(go);
    sideDocChanged();
    updateUi();
}
static std::wstring baseName() {
    std::wstring s = tab()->doc->title;
    return s.size() > 4 && !_wcsicmp(s.c_str() + s.size() - 4, L".pdf") ? s.substr(0, s.size() - 4) : s;
}
static std::wstring pageOf(int i, int n) { return T(L"Trang ", L"Page ") + std::to_wstring(i) + L"/" + std::to_wstring(n); }
static std::wstring safeName(std::wstring s) { for (auto& c : s) if (wcschr(L"\\/:*?\"<>|", c) || c < 32) c = L'_'; return s; }
static bool readFile(const std::wstring& p, Bytes& out) {
    HANDLE h = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    LARGE_INTEGER z{};
    DWORD got = 0;
    bool ok = h != INVALID_HANDLE_VALUE && GetFileSizeEx(h, &z) && z.QuadPart > 0 && z.QuadPart < (1 << 30);
    if (ok) { out.resize((size_t)z.QuadPart); ok = ReadFile(h, out.data(), (DWORD)out.size(), &got, nullptr) && got == out.size(); }
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    return ok;
}
struct ScanOpts { int look = 0; bool a4 = true; };  // look: 0 giữ nguyên, 1 làm sạch nền, 2 đen trắng
static bool addImagePage(Doc& d, const std::wstring& f, int frame, const ScanOpts& s) {
    Pixels p;
    int o = 1;
    if (!loadImage(f, p, &o, true, frame)) return false;
    std::wstring ext = f.substr(f.find_last_of(L'.') + 1);
    for (auto& c : ext) c = towlower(c);
    Bytes jpg;
    // JPEG không xoay, không chỉnh màu: nhúng nguyên bản để giữ chất lượng và dung lượng.
    if (!s.look && o == 1 && (ext == L"jpg" || ext == L"jpeg") && readFile(f, jpg) && d.insertImagePage(jpg, p, d.pageCount(), s.a4)) return true;
    jpg.clear();
    p = {};
    if (!loadImage(f, p, nullptr, false, frame)) return false;
    if (s.look) cleanScan(p, s.look == 2);
    // PNG, GIF giữ không mất dữ liệu; ảnh scan TIFF, BMP nhiều màu thì nén JPEG vì để nguyên rất nặng.
    bool lossless = !s.look && (ext == L"png" || ext == L"gif");
    if (!lossless && !isBilevel(p) && !encodeJpeg(p, jpg)) jpg.clear();
    return d.insertImagePage(jpg, p, d.pageCount(), s.a4);
}
// Danh sách đánh số cho hộp thoại, rút gọn nếu quá dài so với màn hình.
static std::wstring numbered(const std::vector<std::wstring>& v) {
    std::wstring s;
    for (size_t i = 0; i < v.size(); ++i) {
        if (v.size() > 16 && i == 14) { s += L"…\n"; i = v.size() - 1; }
        s += std::to_wstring(i + 1) + L". " + v[i] + L"\n";
    }
    return s;
}
static void images(bool intoCurrent, std::vector<std::wstring> v = {}) {
    if (v.empty()) v = pickFiles(false, true);
    if (v.empty()) return;
    std::sort(v.begin(), v.end(), [](auto& a, auto& b) { return StrCmpLogicalW(a.c_str(), b.c_str()) < 0; });
    std::vector<int> frames;
    std::vector<std::wstring> names;
    int total = 0;
    for (auto& f : v) {
        frames.push_back(imageFrames(f));
        total += frames.back();
        names.push_back(f.substr(f.find_last_of(L'\\') + 1) + (frames.back() > 1 ? L" (" + std::to_wstring(frames.back()) + T(L" trang)", L" pages)") : L""));
    }
    std::vector<int> order;
    std::vector<Field> f{{Field::Label, numbered(names), L""}};
    if (v.size() > 1) f.push_back({Field::Edit, T(L"Thứ tự (ví dụ 2, 1, 3-5):", L"Order (e.g. 2, 1, 3-5):"), L"1-" + std::to_wstring(v.size())});
    size_t k = f.size();
    f.push_back({Field::Combo, T(L"Màu sắc:", L"Appearance:"), L"", {T(L"Giữ nguyên", L"Original"), T(L"Làm sạch nền giấy", L"Clean up paper background"), T(L"Đen trắng (nhẹ nhất)", L"Black and white (smallest)")}, std::clamp(regInt(L"ScanLook", 0), 0, 2)});
    f.push_back({Field::Combo, T(L"Khổ trang:", L"Page size:"), L"", {L"A4", T(L"Theo kích thước ảnh", L"Match the image")}, std::clamp(regInt(L"ScanPage", 0), 0, 1)});
    f.push_back({Field::Check, T(L"Nhận dạng chữ (OCR) để tìm và sao chép được", L"Recognize text (OCR) so it can be searched"), L"", {}, regInt(L"ScanOcr", 1)});
    for (;;) {
        if (!form(hMain, T(L"Chuyển scan/ảnh thành PDF", L"Scans/images to PDF"), f, intoCurrent ? T(L"Chèn", L"Insert") : T(L"Tạo PDF", L"Create PDF"))) return;
        if (v.size() == 1) { order = {0}; break; }
        if (parsePageRange(f[1].value, (int)v.size(), order)) break;
        message(T(L"Thứ tự không hợp lệ.", L"Invalid order."), MB_ICONWARNING);
    }
    ScanOpts so{std::max(0, f[k].sel), f[k + 1].sel != 1};
    regSet(L"ScanLook", so.look);
    regSet(L"ScanPage", so.a4 ? 0 : 1);
    const bool ocr = f[k + 2].sel != 0;
    regSet(L"ScanOcr", ocr);
    auto d = std::make_shared<Doc>();
    d->createEmpty();
    std::wstring bad;
    int done = 0;
    total = 0;
    for (int i : order) total += frames[i];
    auto pr = std::make_unique<Progress>(T(L"Đang chuyển ảnh thành PDF", L"Converting images to PDF"), true);
    for (int i : order) {
        if (!frames[i]) bad += L"\n" + names[i];
        for (int n = 0; n < frames[i]; ++n) {
            if (pr->stopped()) return;
            pr->step(done, total, pageOf(done + 1, total));
            ++done;
            if (!addImagePage(*d, v[i], n, so)) bad += L"\n" + names[i] + (frames[i] > 1 ? T(L", trang ", L", page ") + std::to_wstring(n + 1) : L"");
        }
    }
    pr.reset();
    if (int n = d->pageCount()) {
        if (intoCurrent) {
            std::vector<int> all;
            for (int i = 0; i < n; ++i) all.push_back(i);
            int at = targetPages().back() + 1;
            if (tab()->doc->insertFrom(*d, all, at)) {
                pagesChanged(at);
                for (int& i : all) i += at;
                if (ocr) ocrStart(tab()->doc, all);
            }
        } else {
            std::wstring t = v[order[0]].substr(v[order[0]].find_last_of(L'\\') + 1);
            openNew(d, t.substr(0, t.find_last_of(L'.')));
            status(T(L"Đã tạo PDF. Bấm Lưu để ghi ra file.", L"PDF created. Click Save to write it to a file."));
            std::vector<int> all;
            for (int i = 0; i < n; ++i) all.push_back(i);
            if (ocr) ocrStart(d, all);
        }
    }
    if (!bad.empty()) message(T(L"Không đọc được:", L"Could not read:") + bad, MB_ICONWARNING);
}
void openMany(const std::vector<std::wstring>& v) {
    std::vector<std::wstring> im;
    for (auto& f : v) if (isImageFile(f)) im.push_back(f); else openPath(f);
    if (!im.empty()) images(false, im);
}
static void merge() {
    auto v = pickFiles(true, true);
    if (v.empty()) return;
    std::sort(v.begin(), v.end(), [](auto& a, auto& b) { return StrCmpLogicalW(a.c_str(), b.c_str()) < 0; });
    // Cho người dùng sắp lại thứ tự bằng cách sửa danh sách.
    std::vector<std::wstring> names;
    for (auto& p : v) names.push_back(p.substr(p.find_last_of(L'\\') + 1));
    std::wstring s = numbered(names), def;
    if (v.size() > 16) def = L"1-" + std::to_wstring(v.size());
    else for (size_t i = 0; i < v.size(); ++i) def += (i ? L", " : L"") + std::to_wstring(i + 1);
    std::vector<int> order;
    std::vector<Field> f{{Field::Label, s, L""}, {Field::Edit, T(L"Thứ tự ghép:", L"Order:"), def}};
    do { if (!form(hMain, T(L"Ghép PDF", L"Merge PDFs"), f, T(L"Ghép", L"Merge"))) return; } while (!parsePageRange(f[1].value, (int)v.size(), order) && message(T(L"Thứ tự không hợp lệ.", L"Invalid order."), MB_ICONWARNING));
    auto d = std::make_shared<Doc>();
    d->createEmpty();
    auto pr = std::make_unique<Progress>(T(L"Đang ghép PDF", L"Merging"), true);
    int done = 0;
    for (int i : order) {
        if (pr->stopped()) return;
        pr->step(done, (int)order.size(), std::to_wstring(done + 1) + L"/" + std::to_wstring(order.size()) + L": " + names[i]);
        ++done;
        auto s2 = loadDoc(v[i]);
        if (!s2) return;
        std::vector<int> all(s2->pageCount());
        for (size_t k = 0; k < all.size(); ++k) all[k] = (int)k;
        if (!d->insertFrom(*s2, all, d->pageCount())) { message(T(L"Không ghép được file:\n", L"Could not merge:\n") + v[i], MB_ICONERROR); return; }
    }
    pr.reset();
    openNew(d, T(L"File ghép", L"Merged"));
}
// Mặc định xoay cả tài liệu; đang chọn trang ở thanh bên thì chỉ xoay các trang đó.
static std::vector<int> rotateTargets() {
    Tab* t = tab();
    if (g_sidePanel == 0 && !t->thumbSel.empty()) return {t->thumbSel.begin(), t->thumbSel.end()};
    std::vector<int> v(t->doc->pageCount());
    for (int i = 0; i < (int)v.size(); ++i) v[i] = i;
    return v;
}
static void rotate(const std::vector<int>& v, int quarters) {
    Tab* t = tab();
    auto sel = t->thumbSel;
    int c = t->cur, n = (int)v.size();
    { Progress pr(T(L"Đang xoay trang", L"Rotating pages")); pr.step(0, 1); t->doc->rotatePages(v, quarters); }
    pagesChanged(c);
    t->thumbSel = sel;
    sideRefresh();
    status(n == t->doc->pageCount() ? T(L"Đã xoay toàn bộ tài liệu. Muốn xoay riêng trang nào, chọn trang đó ở thanh bên trước.", L"Rotated the whole document. To rotate only some pages, select them in the sidebar first.")
                                    : T(L"Đã xoay ", L"Rotated ") + std::to_wstring(n) + T(L" trang.", L" page(s)."));
}
static std::wstring documentsDir() {
    wchar_t p[MAX_PATH] = L"";
    SHGetFolderPathW(nullptr, CSIDL_PERSONAL, nullptr, 0, p);
    return p;
}
static void splitRange() {
    Tab* t = tab();
    const int total = t->doc->pageCount();
    std::vector<int> sel = targetPages();
    int a = 1, b = total;
    if (sel.size() > 1) a = *std::min_element(sel.begin(), sel.end()) + 1, b = *std::max_element(sel.begin(), sel.end()) + 1;
    const std::wstring base = safeName(baseName());
    auto name = [base](const std::vector<std::wstring>& v) { return base + T(L"_trang_", L"_page_") + v[0] + T(L"_den_", L"_to_") + v[1]; };
    std::wstring dir = t->doc->path;
    size_t cut = dir.find_last_of(L"\\/");
    dir = cut == std::wstring::npos ? documentsDir() : dir.substr(0, cut < 3 ? cut + 1 : cut);
    std::vector<Field> f{{Field::Edit, T(L"Từ trang:", L"From page:"), std::to_wstring(a)},
                         {Field::Edit, T(L"Đến trang (tài liệu có ", L"To page (the document has ") + std::to_wstring(total) + T(L" trang):", L" pages):"), std::to_wstring(b)},
                         {Field::Edit, T(L"Tên file:", L"File name:"), name({std::to_wstring(a), std::to_wstring(b)})},
                         {Field::Folder, T(L"Lưu vào thư mục:", L"Save in folder:"), dir},
                         {Field::Check, T(L"Mở file vừa tách", L"Open the new file"), L"", {}, 0}};
    f[2].derive = name;
    auto page = [](const std::wstring& s) {
        wchar_t* e = nullptr;
        long n = wcstol(s.c_str(), &e, 10);
        while (*e == L' ') ++e;
        return *e || n > 1000000 ? 0 : (int)n;
    };
    while (form(hMain, T(L"Tách file theo trang", L"Split by page range"), f, T(L"Tách", L"Split"))) {
        a = page(f[0].value);
        b = page(f[1].value);
        if (a < 1 || b < a || b > total) { message(T(L"Số trang không hợp lệ. Tài liệu có ", L"Invalid page numbers. The document has ") + std::to_wstring(total) + T(L" trang.", L" pages."), MB_ICONWARNING); continue; }
        std::wstring n = safeName(f[2].value), d = f[3].value;
        while (!n.empty() && (n.back() == L' ' || n.back() == L'.')) n.pop_back();
        if (n.size() > 4 && !_wcsicmp(n.c_str() + n.size() - 4, L".pdf")) n.resize(n.size() - 4);
        if (n.empty()) { message(T(L"Hãy nhập tên file.", L"Enter a file name."), MB_ICONWARNING); continue; }
        while (!d.empty() && d.back() == L' ') d.pop_back();
        DWORD at = d.empty() ? INVALID_FILE_ATTRIBUTES : GetFileAttributesW(d.c_str());
        if (at == INVALID_FILE_ATTRIBUTES || !(at & FILE_ATTRIBUTE_DIRECTORY)) { message(T(L"Không tìm thấy thư mục này:\n", L"This folder does not exist:\n") + d, MB_ICONWARNING); continue; }
        std::wstring p = d + (d.back() == L'\\' ? L"" : L"\\") + n + L".pdf", e;
        bool open = false;
        for (auto& o : tabs) open |= !_wcsicmp(o->doc->path.c_str(), p.c_str());
        if (open) { message(T(L"File đó đang mở. Hãy chọn tên khác.", L"That file is open. Choose another name."), MB_ICONWARNING); continue; }
        if (GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES && message(T(L"Đã có file này. Ghi đè?\n", L"This file exists. Replace it?\n") + p, MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) continue;
        auto pr = std::make_unique<Progress>(T(L"Đang tách file", L"Splitting"));
        pr->step(0, 1, n + L".pdf");
        report(-1);
        std::vector<int> v;
        for (int i = a - 1; i < b; ++i) v.push_back(i);
        Doc x;
        if (!x.createEmpty() || !x.insertFrom(*t->doc, v, 0) || !x.saveTo(p, false, &e)) { message(T(L"Không ghi được file:\n", L"Could not write:\n") + p + L"\n" + e, MB_ICONERROR); continue; }
        pr.reset();
        if (f[4].sel) openPath(p);
        status(T(L"Đã tách ra ", L"Saved ") + p);
        return;
    }
}
static void split() {
    Tab* t = tab();
    std::vector<Field> f{{Field::Edit, T(L"Số trang trong mỗi file:", L"Pages per file:"), L"1"}};
    if (!form(hMain, T(L"Chia đều thành nhiều file", L"Split evenly"), f, T(L"Chọn thư mục…", L"Choose folder…"))) return;
    int n = _wtoi(f[0].value.c_str()), total = t->doc->pageCount();
    if (n < 1) { message(T(L"Số trang không hợp lệ.", L"Invalid number."), MB_ICONWARNING); return; }
    std::wstring dir = pickFolder(T(L"Chọn thư mục để lưu các file", L"Choose a folder for the files"));
    if (dir.empty()) return;
    int made = 0, skipped = 0;
    const int parts = (total + n - 1) / n;
    auto pr = std::make_unique<Progress>(T(L"Đang tách file", L"Splitting"), true);
    for (int a = 0; a < total && !pr->stopped(); a += n) {
        pr->step(a / n, parts, std::wstring(T(L"File ", L"File ")) + std::to_wstring(a / n + 1) + L"/" + std::to_wstring(parts));
        std::vector<int> v;
        for (int i = a; i < std::min(total, a + n); ++i) v.push_back(i);
        std::wstring p = dir + L"\\" + safeName(baseName()) + L"_" + std::to_wstring(a + 1) + (v.size() > 1 ? L"-" + std::to_wstring(v.back() + 1) : L"") + L".pdf";
        if (GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES) { ++skipped; continue; }
        Doc d;
        std::wstring e;
        if (!d.createEmpty() || !d.insertFrom(*t->doc, v, 0) || !d.saveTo(p, false, &e)) { message(T(L"Không ghi được file:\n", L"Could not write:\n") + p + L"\n" + e, MB_ICONERROR); return; }
        ++made;
    }
    pr.reset();
    message(T(L"Đã tạo ", L"Created ") + std::to_wstring(made) + T(L" file.", L" files.") + (skipped ? T(L" Bỏ qua ", L" Skipped ") + std::to_wstring(skipped) + T(L" file vì đã có sẵn trong thư mục.", L" that already exist.") : L""));
}
static void exportImages() {
    Tab* t = tab();
    std::vector<int> v;
    std::vector<Field> r;
    if (!askRange(T(L"Xuất trang thành ảnh PNG", L"Export pages as PNG"), t->doc->pageCount() > 1 ? L"1-" + std::to_wstring(t->doc->pageCount()) : L"1", v, T(L"Chọn thư mục…", L"Choose folder…"),
                  {{Field::Combo, T(L"Độ nét:", L"Resolution:"), L"", {L"96 dpi", L"150 dpi", L"300 dpi"}, 1}}, &r)) return;
    std::wstring dir = pickFolder(T(L"Chọn thư mục để lưu ảnh", L"Choose a folder for the images"));
    if (dir.empty()) return;
    int dpi = r[1].sel == 0 ? 96 : r[1].sel == 1 ? 150 : 300, done = 0, at = 0;
    auto pr = std::make_unique<Progress>(T(L"Đang xuất ảnh", L"Exporting images"), true);
    for (int i : v) {
        if (pr->stopped()) break;
        pr->step(at, (int)v.size(), pageOf(at + 1, (int)v.size()));
        ++at;
        PtD s = t->doc->pageSize(i);
        Pixels p;
        int w = std::max(1, (int)std::lround(s.x * dpi / 72)), h = std::max(1, (int)std::lround(s.y * dpi / 72));
        if ((long long)w * h > 120000000) continue;
        { PdfLock l; t->doc->render(i, w, h, 0, 0, w, h, 0, PageColors::Normal, true, false, p); }
        for (auto& c : p.px) c |= 0xFF000000;
        std::wstring f = dir + L"\\" + safeName(baseName()) + L"_" + std::to_wstring(i + 1) + L".png";
        if (GetFileAttributesW(f.c_str()) != INVALID_FILE_ATTRIBUTES && message(T(L"File đã có, ghi đè?\n", L"File exists. Overwrite?\n") + f, MB_YESNO | MB_ICONQUESTION) != IDYES) continue;
        if (!savePng(f, p)) { message(T(L"Không ghi được file:\n", L"Could not write:\n") + f, MB_ICONERROR); return; }
        ++done;
    }
    pr.reset();
    message(T(L"Đã xuất ", L"Exported ") + std::to_wstring(done) + T(L" ảnh.", L" images."));
}
static bool writeFile(const std::wstring& p, const void* d, size_t n) {
    HANDLE h = CreateFileW(p.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
    DWORD put = 0;
    bool ok = h != INVALID_HANDLE_VALUE && WriteFile(h, d, (DWORD)n, &put, nullptr) && put == n;
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    if (!ok) message(T(L"Không ghi được file:\n", L"Could not write:\n") + p, MB_ICONERROR);
    return ok;
}
bool g_askName = true;
void setAskName(bool on) { g_askName = on; regSet(L"AskName", on); }
static bool outlineAllowed(Doc& d) {
    PdfLock l;
    if (FPDF_GetSignatureCount(d.d) > 0) { message(T(L"File này có chữ ký số. Sửa bookmark sẽ làm hỏng chữ ký nên không thực hiện.", L"This file is digitally signed. Changing bookmarks would break the signature, so nothing was changed."), MB_ICONWARNING); return false; }
    if (FPDF_GetSecurityHandlerRevision(d.d) >= 0) { message(T(L"File này có mật khẩu. Hãy dùng Công cụ → Bỏ mật khẩu, mở bản mới rồi tạo bookmark.", L"This file is password protected. Use Tools → Unlock, open the new copy, then add bookmarks."), MB_ICONWARNING); return false; }
    return true;
}
static bool applyOutline(Tab& t, const std::vector<OutlineItem>& w, const std::wstring& done) {
    bool ok;
    { Progress pr(T(L"Đang ghi bookmark", L"Writing bookmarks")); ok = t.doc->setOutline(w); }
    if (!ok) { message(T(L"Không ghi được bookmark vào file này.", L"Could not write bookmarks to this file."), MB_ICONERROR); return false; }
    t.outlineLoaded = false;
    t.notesStructure = -1;
    t.ann = {};
    if (g_sidePanel != 1) sideShow(1);
    sideDocChanged();
    viewInvalidate();
    updateUi();
    status(done);
    return true;
}
// Danh sách đang hiện ở thanh bên, giữ cả trạng thái mở, đóng của từng mục.
static std::vector<OutlineItem> bookmarks(Tab& t) { return t.outlineLoaded ? t.outline : t.doc->outline(); }
static std::wstring cleanTitle(std::wstring s) {
    for (auto& c : s) if (c < 32) c = L' ';
    for (size_t i; (i = s.find(L"  ")) != std::wstring::npos;) s.erase(i, 1);
    while (!s.empty() && s.back() == L' ') s.pop_back();
    if (!s.empty() && s[0] == L' ') s.erase(0, 1);
    return s;
}
void bookmarkAdd(int page, double y, std::wstring name) {
    Tab* t = tab();
    if (!t || page < 0 || page >= t->doc->pageCount() || !outlineAllowed(*t->doc)) return;
    name = cleanTitle(name).substr(0, 200);
    if (name.empty()) name = T(L"Trang ", L"Page ") + std::to_wstring(page + 1);
    auto v = bookmarks(*t);
    // Mục đứng ngay trước theo thứ tự trong tài liệu.
    int prev = -1;
    auto before = [](const OutlineItem& a, int pg, double yy) { return a.page < pg || (a.page == pg && (yy < 0 ? a.y < 0 : a.y < 0 || a.y >= yy)); };
    for (int i = 0; i < (int)v.size(); ++i)
        if (v[i].page >= 0 && before(v[i], page, y) && (prev < 0 || before(v[prev], v[i].page, v[i].y))) prev = i;
    std::vector<Field> f{{Field::Edit, T(L"Tên bookmark:", L"Bookmark name:"), name}};
    if (prev >= 0) {
        std::wstring p = L"\"" + (v[prev].title.size() > 40 ? v[prev].title.substr(0, 40) + L"…" : v[prev].title) + L"\"";
        f.push_back({Field::Combo, T(L"Vị trí:", L"Position:"), L"", {T(L"Cùng cấp với ", L"Same level as ") + p, T(L"Mục con của ", L"Inside ") + p}, 0});
        if (v[prev].depth > 0) f[1].options.push_back(T(L"Cấp ngoài cùng", L"Top level"));
    }
    do if (!form(hMain, T(L"Thêm bookmark, trang ", L"Add bookmark, page ") + std::to_wstring(page + 1), f, T(L"Thêm", L"Add"))) return;
    while (cleanTitle(f[0].value).empty());
    OutlineItem o;
    o.title = cleanTitle(f[0].value);
    o.page = page;
    o.y = y;
    int at = 0;
    if (prev >= 0) {
        o.depth = f[1].sel == 1 ? v[prev].depth + 1 : f[1].sel == 2 ? 0 : v[prev].depth;
        if (f[1].sel == 1) v[prev].open = true;
        at = prev + 1;
    }
    while (at < (int)v.size() && v[at].depth > o.depth) ++at;  // không chen vào giữa các mục con của mục khác
    v.insert(v.begin() + at, o);
    applyOutline(*t, v, T(L"Đã thêm bookmark. Nhớ bấm Lưu.", L"Bookmark added. Remember to save."));
}
void bookmarkRename(int i) {
    Tab* t = tab();
    auto v = bookmarks(*t);
    if (i < 0 || i >= (int)v.size() || !outlineAllowed(*t->doc)) return;
    std::vector<Field> f{{Field::Edit, T(L"Tên bookmark:", L"Bookmark name:"), v[i].title}};
    if (!form(hMain, T(L"Đổi tên bookmark", L"Rename bookmark"), f) || cleanTitle(f[0].value).empty() || cleanTitle(f[0].value) == v[i].title) return;
    v[i].title = cleanTitle(f[0].value);
    applyOutline(*t, v, T(L"Đã đổi tên bookmark. Nhớ bấm Lưu.", L"Bookmark renamed. Remember to save."));
}
void bookmarkDelete(int i) {
    Tab* t = tab();
    auto v = bookmarks(*t);
    if (i < 0 || i >= (int)v.size() || !outlineAllowed(*t->doc)) return;
    int e = i + 1;
    while (e < (int)v.size() && v[e].depth > v[i].depth) ++e;
    v.erase(v.begin() + i, v.begin() + e);
    applyOutline(*t, v, T(L"Đã xoá bookmark. Bấm Ctrl+Z để hoàn tác.", L"Bookmark deleted. Press Ctrl+Z to undo."));
}
static POINT below(int id);
static void makeOutline() {
    Tab* t = tab();
    auto d = t->doc;
    if (!outlineAllowed(*d)) return;
    std::vector<OutlineItem> v = d->outline();
    if (!v.empty()) {
        int c = popup({{C_POPUP0, T(L"Sửa bookmark hiện có…", L"Edit the current outline…")}, {C_POPUP0 + 1, T(L"Tạo lại từ nội dung…", L"Create again from content…")}}, below(C_OUTLINE));
        if (!c) return;
        if (c == C_POPUP0 + 1) v.clear();
    }
    const bool made = v.empty();
    if (made) {
        {
            Progress pr(T(L"Đang tìm tiêu đề trong tài liệu", L"Looking for headings"), true);
            pr.step(0, 1);
            v = d->guessOutline();
            if (pr.stopped()) return;
        }
        if (v.empty()) {
            int n = 0;
            for (int i = 0; i < std::min(d->pageCount(), 30); ++i) n += d->pageText(i).size() > 20;
            if (!n) {
                if (message(T(L"Tài liệu này là ảnh scan, chưa có chữ để tìm tiêu đề. Nhận dạng chữ (OCR) trước nhé?", L"This document is a scan with no text. Recognize its text (OCR) first?"), MB_YESNO | MB_ICONQUESTION) == IDYES) cmd(C_OCR);
                return;
            }
        }
    }
    // Mỗi mục một dòng: thụt hai dấu cách cho mỗi cấp, số trang ở cuối sau dấu gạch đứng.
    std::wstring s;
    for (auto& o : v) s += std::wstring(o.depth * 2, L' ') + cleanTitle(o.title) + L" | " + std::to_wstring(o.page + 1) + L"\r\n";
    std::vector<Field> f{{Field::Multi, (v.empty() ? T(L"Không tìm thấy tiêu đề nào, bạn có thể tự nhập. ", L"No headings were found; you can type them in. ") : std::to_wstring(v.size()) + T(L" mục. Xem lại, sửa hoặc xoá dòng thừa. ", L" entries. Review, edit or delete lines. ")) +
                              std::wstring(T(L"Mỗi dòng một mục: tên | số trang. Thụt đầu dòng 2 dấu cách để thành mục con.", L"One entry per line: title | page. Indent by 2 spaces to nest.")), s}};
    f[0].rows = 24;
    while (form(hMain, T(L"Bookmark (mục lục)", L"Bookmarks (outline)"), f, T(L"Tạo bookmark", L"Create"))) {
        std::vector<OutlineItem> w;
        std::wstring bad;
        std::wstring all = f[0].value;
        std::erase(all, L'\r');
        for (size_t a = 0; a < all.size() && bad.empty();) {
            size_t e = std::min(all.find(L'\n', a), all.size());
            std::wstring ln = all.substr(a, e - a);
            a = e + 1;
            size_t in = 0, sp = 0;
            for (; in < ln.size() && (ln[in] == L' ' || ln[in] == L'\t'); ++in) sp += ln[in] == L'\t' ? 2 : 1;
            while (!ln.empty() && ln.back() <= 32) ln.pop_back();
            if (ln.size() <= in) continue;
            size_t bar = ln.rfind(L'|');
            OutlineItem o;
            o.page = bar == std::wstring::npos ? -1 : _wtoi(ln.c_str() + bar + 1) - 1;
            auto same = [&](const OutlineItem& q) { return q.page == o.page && cleanTitle(q.title) == cleanTitle(ln.substr(in, bar - in)); };
            const auto old = bar == std::wstring::npos ? v.end() : std::find_if(v.begin(), v.end(), same);
            // Số trang 0 chỉ dành cho mục có sẵn không trỏ tới trang nào, ví dụ liên kết web.
            if ((o.page < 0 && old == v.end()) || o.page >= d->pageCount()) { bad = ln.substr(in); break; }
            o.title = ln.substr(in, bar > in ? bar - in : 0);
            while (!o.title.empty() && o.title.back() == L' ') o.title.pop_back();
            if (o.title.empty()) { bad = ln; break; }
            o.depth = w.empty() ? 0 : std::min((int)sp / 2, w.back().depth + 1);
            o.open = o.depth == 0;
            if (old != v.end()) { o.y = old->y; o.uri = old->uri; o.open = old->open; }
            w.push_back(o);
        }
        if (!bad.empty()) { message(T(L"Dòng này thiếu tên hoặc số trang không đúng:\n", L"This line has no title or a wrong page number:\n") + bad, MB_ICONWARNING); continue; }
        applyOutline(*t, w, T(L"Đã ghi bookmark. Nhớ bấm Lưu.", L"Bookmarks updated. Remember to save."));
        return;
    }
}
static void exportText() {
    Tab* t = tab();
    std::wstring p = pickSave(safeName(baseName()) + L".txt", L"Text (*.txt)\0*.txt\0", L"txt");
    if (p.empty()) return;
    std::string s = "\xEF\xBB\xBF";
    auto pr = std::make_unique<Progress>(T(L"Đang xuất chữ", L"Exporting text"), true);
    for (int i = 0, n = t->doc->pageCount(); i < n; ++i) {
        if (pr->stopped()) return;
        pr->step(i, n, pageOf(i + 1, n));
        s += utf16to8(t->doc->pageText(i)) + "\r\n\r\n";
    }
    pr.reset();
    if (writeFile(p, s.data(), s.size())) status(T(L"Đã xuất chữ.", L"Text exported."));
}
static void attachments() {
    Tab* t = tab();
    PdfLock l;
    int n = FPDFDoc_GetAttachmentCount(t->doc->d);
    if (n <= 0) { message(T(L"Tài liệu này không có file đính kèm.", L"This document has no attachments.")); return; }
    std::vector<Field> f{{Field::Combo, T(L"Chọn file để lưu ra máy:", L"Choose a file to save:"), L""}};
    for (int i = 0; i < n; ++i) {
        FPDF_ATTACHMENT a = FPDFDoc_GetAttachment(t->doc->d, i);
        std::wstring s(FPDFAttachment_GetName(a, nullptr, 0) / 2 + 1, 0);
        FPDFAttachment_GetName(a, (FPDF_WCHAR*)s.data(), (unsigned long)s.size() * 2);
        f[0].options.push_back(s.c_str());
    }
    if (!form(hMain, T(L"File đính kèm", L"Attachments"), f, T(L"Lưu…", L"Save…")) || f[0].sel < 0) return;
    std::wstring name = f[0].options[f[0].sel];
    std::wstring p = pickSave(safeName(name.substr(name.find_last_of(L"\\/") + 1)), L"*.*\0*.*\0", nullptr);
    if (p.empty()) return;
    FPDF_ATTACHMENT a = FPDFDoc_GetAttachment(t->doc->d, f[0].sel);
    unsigned long z = 0;
    Bytes b;
    if (!FPDFAttachment_GetFile(a, nullptr, 0, &z)) z = 0;
    b.resize(z);
    if (!z || !FPDFAttachment_GetFile(a, b.data(), z, &z)) { message(T(L"Không đọc được file đính kèm.", L"Could not read the attachment."), MB_ICONERROR); return; }
    if (writeFile(p, b.data(), b.size())) status(T(L"Đã lưu file đính kèm.", L"Attachment saved."));
}
static void properties() {
    Tab* t = tab();
    Doc& d = *t->doc;
    PdfLock l;
    std::wstring s;
    auto add = [&](const wchar_t* k, const std::wstring& v) { if (!v.empty()) s += std::wstring(k) + L": " + v + L"\n"; };
    auto date = [](const std::wstring& x) { return x.size() >= 16 && x[0] == L'D' ? x.substr(8, 2) + L"/" + x.substr(6, 2) + L"/" + x.substr(2, 4) + L" " + x.substr(10, 2) + L":" + x.substr(12, 2) : L""; };
    add(T(L"File", L"File"), d.path);
    WIN32_FILE_ATTRIBUTE_DATA a{};
    if (!d.path.empty() && GetFileAttributesExW(d.path.c_str(), GetFileExInfoStandard, &a)) {
        double z = a.nFileSizeLow;
        add(T(L"Dung lượng", L"Size"), z > 1048576 ? pretty(z / 1048576, 1) + L" MB" : pretty(z / 1024) + L" KB");
    }
    add(T(L"Tiêu đề", L"Title"), d.meta("Title"));
    add(T(L"Tác giả", L"Author"), d.meta("Author"));
    add(T(L"Chủ đề", L"Subject"), d.meta("Subject"));
    add(T(L"Từ khoá", L"Keywords"), d.meta("Keywords"));
    add(T(L"Tạo bằng", L"Creator"), d.meta("Creator"));
    add(T(L"Bộ xuất PDF", L"Producer"), d.meta("Producer"));
    add(T(L"Ngày tạo", L"Created"), date(d.meta("CreationDate")));
    add(T(L"Ngày sửa", L"Modified"), date(d.meta("ModDate")));
    int v = 0;
    if (FPDF_GetFileVersion(d.d, &v)) add(T(L"Phiên bản PDF", L"PDF version"), std::to_wstring(v / 10) + L"." + std::to_wstring(v % 10));
    add(T(L"Số trang", L"Pages"), std::to_wstring(d.pageCount()));
    add(T(L"Mã hoá", L"Encrypted"), FPDF_GetSecurityHandlerRevision(d.d) >= 0 ? T(L"Có", L"Yes") : T(L"Không", L"No"));
    int n = FPDF_GetSignatureCount(d.d);
    add(T(L"Chữ ký số", L"Digital signatures"), n > 0 ? std::to_wstring(n) + T(L" (phần mềm chưa kiểm tra tính hợp lệ)", L" (validity is not checked)") : T(L"Không có", L"None"));
    for (int i = 0; i < n; ++i) {
        FPDF_SIGNATURE sg = FPDF_GetSignatureObject(d.d, i);
        char tm[64] = "";
        FPDFSignatureObj_GetTime(sg, tm, sizeof tm);
        add(T(L"  Thời điểm ký", L"  Signed at"), date(utf8to16(tm)));
    }
    message(s);
}
static void sign() {
    std::wstring f = dataDir() + L"\\signature.png";
    bool have = GetFileAttributesW(f.c_str()) != INVALID_FILE_ATTRIBUTES;
    POINT p;
    GetCursorPos(&p);
    int c = popup({{1, T(L"Dùng chữ ký đã lưu", L"Use saved signature"), false, have}, {2, T(L"Vẽ chữ ký mới…", L"Draw a new signature…")}, {3, T(L"Lấy từ ảnh…", L"From an image…")}}, p);
    Pixels x;
    if (c == 1) { if (!loadImage(f, x)) return; }
    else if (c == 2) { if (!drawSignature(hMain, x)) return; savePng(f, x); }
    else if (c == 3) {
        auto v = pickFiles(false, false);
        if (v.empty()) return;
        if (!loadImage(v[0], x)) { message(T(L"Không đọc được ảnh này.", L"This image could not be read."), MB_ICONERROR); return; }
        if (message(T(L"Xoá nền trắng của ảnh chữ ký?", L"Remove the white background?"), MB_YESNO | MB_ICONQUESTION) == IDYES) whiteToAlpha(x);
        savePng(f, x);
    } else return;
    viewSetImage(std::move(x));
}
static void speakNext() {
    Tab* t = tab();
    while (t && speakPage >= 0 && speakPage < t->doc->pageCount()) {
        std::wstring s = t->doc->pageText(speakPage);
        for (auto& c : s) if (c == L'\r' || c == L'\n') c = L' ';
        if (s.find_first_not_of(L' ') != std::wstring::npos) {
            if (t->cur != speakPage) viewGoto(speakPage);
            voice->Speak(s.c_str(), SPF_ASYNC | SPF_IS_NOT_XML, nullptr);
            return;
        }
        ++speakPage;
    }
    speakPage = -1;
    updateUi();
}
static void readAloud() {
    if (speakPage >= 0) { stopSpeech(); updateUi(); return; }
    if (!voice) {
        if (FAILED(CoCreateInstance(CLSID_SpVoice, nullptr, CLSCTX_ALL, IID_ISpVoice, (void**)&voice))) { voice = nullptr; message(T(L"Windows chưa có giọng đọc nào.", L"No speech voice is installed in Windows."), MB_ICONWARNING); return; }
        voice->SetNotifyWindowMessage(hMain, WM_APP_SPEECH, 0, 0);
        voice->SetInterest(SPFEI(SPEI_END_INPUT_STREAM), SPFEI(SPEI_END_INPUT_STREAM));
    }
    speakPage = tab()->cur;
    status(T(L"Đang đọc. Bấm lại để dừng. Muốn đọc tiếng Việt cần cài giọng Việt trong Windows.", L"Reading. Click again to stop."));
    speakNext();
    updateUi();
}

static void fullScreen(bool on) {
    static WINDOWPLACEMENT wp{sizeof wp};
    if (on == g_full || (on && !tab())) return;
    LONG_PTR st = GetWindowLongPtrW(hMain, GWL_STYLE);
    Tab* t = tab();
    static int oldFit = 1;
    static bool oldCont = true;
    g_full = on;
    if (on) {
        GetWindowPlacement(hMain, &wp);
        MONITORINFO mi{sizeof mi};
        GetMonitorInfoW(MonitorFromWindow(hMain, MONITOR_DEFAULTTONEAREST), &mi);
        if (t) { oldFit = t->fit; oldCont = t->cont; t->fit = 2; t->cont = false; }
        SetWindowLongPtrW(hMain, GWL_STYLE, st & ~WS_OVERLAPPEDWINDOW);
        SetWindowPos(hMain, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top, SWP_FRAMECHANGED | SWP_NOOWNERZORDER);
    } else {
        if (t) { t->fit = oldFit; t->cont = oldCont; }
        SetWindowLongPtrW(hMain, GWL_STYLE, st | WS_OVERLAPPEDWINDOW);
        SetWindowPlacement(hMain, &wp);
        SetWindowPos(hMain, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
    }
    layoutMain();
    viewLayout(false);
    if (t) viewGoto(t->cur);
    SetFocus(hView);
}

static POINT below(int id) {
    for (auto& b : topBoxes) if (b.id == id) { POINT p{b.r.left, b.r.bottom + S(2)}; ClientToScreen(hTop, &p); return p; }
    POINT p;
    GetCursorPos(&p);
    return p;
}

void cmd(int id) {
    Tab* t = tab();
    if (id >= C_RECENT0 && id < C_RECENT0 + 15) { if (id - C_RECENT0 < (int)recents.size()) openPath(std::wstring(recents[id - C_RECENT0].path)); return; }
    if (id >= C_COLOR0 && id < C_COLOR0 + 8) {
        (g_tool == Tool::Highlight || g_tool == Tool::Area || g_tool == Tool::Note ? g_markColor : g_color) = kColors[id - C_COLOR0];
        regSet(L"Color", (int)g_color);
        regSet(L"MarkColor", (int)g_markColor);
        updateUi();
        return;
    }
    if (!t && !enabled(id) && id != C_FILEMENU && id != C_EXIT && id != C_ABOUT && id != C_LANG && id != C_AUTOUPD && id != C_ASKNAME && id != C_PRINTFIT && id != C_DEFAULTAPP && id != C_CLEARRECENT && id != C_COLORMORE && id != C_RIBBON) return;
    if (id != C_COPY && id != C_ESC) viewCommitText();
    if (id >= C_TOOL0 && id < C_COLOR0) {
        Tool x = (Tool)(id - C_TOOL0);
        if (viewHasSel() && x >= Tool::Highlight && x <= Tool::Squiggly) { viewApplyMark((Mark)((int)x - (int)Tool::Highlight)); return; }
        if (x == Tool::Image) {
            auto v = pickFiles(false, false);
            Pixels p;
            if (v.empty()) return;
            if (!loadImage(v[0], p)) { message(T(L"Không đọc được ảnh này.", L"This image could not be read."), MB_ICONERROR); return; }
            viewSetImage(std::move(p));
            return;
        }
        viewSetTool(x);
        return;
    }
    switch (id) {
    case C_FILEMENU: {
        std::vector<MenuItem> m{{C_OPEN, T(L"Mở…\tCtrl+O", L"Open…\tCtrl+O")}, {C_IMG2PDF, T(L"Tạo PDF từ scan/ảnh…", L"Create PDF from scans/images…")}, {C_SAVE, T(L"Lưu\tCtrl+S", L"Save\tCtrl+S"), false, enabled(C_SAVE)}, {C_SAVEAS, T(L"Lưu thành…\tCtrl+Shift+S", L"Save as…\tCtrl+Shift+S"), false, t != nullptr},
                                {C_PRINT, T(L"In…\tCtrl+P", L"Print…\tCtrl+P"), false, t != nullptr}, {C_PROPS, T(L"Thông tin tài liệu\tCtrl+D", L"Properties\tCtrl+D"), false, t != nullptr}, {C_CLOSE, T(L"Đóng thẻ\tCtrl+W", L"Close tab\tCtrl+W"), false, t != nullptr}, {0, L""}};
        for (int i = 0; i < std::min(8, (int)recents.size()); ++i) {
            std::wstring n = recents[i].path.substr(recents[i].path.find_last_of(L'\\') + 1), e;
            for (wchar_t c : n) { e += c; if (c == L'&') e += c; }
            m.push_back({C_RECENT0 + i, e});
        }
        if (!recents.empty()) { m.push_back({C_CLEARRECENT, T(L"Xoá danh sách gần đây", L"Clear recent list")}); m.push_back({0, L""}); }
        m.push_back({C_ABOUT, T(L"Giới thiệu", L"About")});
        m.push_back({C_EXIT, T(L"Thoát", L"Exit")});
        if (int c = popup(m, below(C_FILEMENU))) cmd(c);
        break;
    }
    case C_OPEN: for (auto& f : pickFiles(true, true)) openPath(f); break;
    case C_SAVE: if (t->doc->modified() || t->doc->path.empty()) saveTab(*t, false); break;
    case C_SAVEAS: saveTab(*t, true); break;
    case C_PRINT: printDoc(t->doc, t->cur, printFit); break;
    case C_CLOSE: closeTab(curTab); break;
    case C_EXIT: PostMessageW(hMain, WM_CLOSE, 0, 0); break;
    case C_UNDO: case C_REDO: {
        int s = t->doc->structure;
        if (id == C_UNDO ? t->doc->undo() : t->doc->redo()) {
            t->ann = {};
            t->selP0 = -1;
            if (s != t->doc->structure) pagesChanged(std::min(t->cur, t->doc->pageCount() - 1));
            else { t->notesStructure = -1; t->outlineLoaded = false; sideDocChanged(); viewInvalidate(); updateUi(); }
        }
        break;
    }
    case C_COPY: viewCopy(); break;
    case C_SELALL: viewSelectAll(); updateUi(); break;
    case C_DELETE: viewDeleteAnnot(); break;
    case C_EDITANNOT: viewEditAnnot(); break;
    case C_FIND: sideFocusFind(); break;
    case C_FINDNEXT: sideNextHit(1); break;
    case C_FINDPREV: sideNextHit(-1); break;
    case C_ZOOMIN: case C_ZOOMOUT: {
        static const double z[] = {.1, .25, .33, .5, .67, .75, .9, 1, 1.1, 1.25, 1.5, 1.75, 2, 2.5, 3, 4, 5, 6, 8, 12, 16, 24, 32, 64};
        double n = t->zoom;
        if (id == C_ZOOMIN) { for (double v : z) if (v > t->zoom * 1.01) { n = v; break; } }
        else for (double v : z) if (v < t->zoom * .99) n = v;
        viewZoom(n);
        break;
    }
    case C_FITW: viewFit(1); regSet(L"Fit", 1); break;
    case C_FITP: viewFit(2); regSet(L"Fit", 2); break;
    case C_ACTUAL: viewZoom(1); break;
    case C_GOTO: SetFocus(hPage); SendMessageW(hPage, EM_SETSEL, 0, -1); break;
    case C_PREVPAGE: viewGoto(t->cur - (t->two ? 2 : 1)); break;
    case C_NEXTPAGE: viewGoto(t->cur + (t->two ? 2 : 1)); break;
    case C_NEXTTAB: selectTab((curTab + 1) % (int)tabs.size()); break;
    case C_PREVTAB: selectTab((curTab + (int)tabs.size() - 1) % (int)tabs.size()); break;
    case C_FULL: fullScreen(!g_full); break;
    case C_SIDEBAR: { static int last = 0; if (g_sidePanel >= 0) { last = g_sidePanel; sideShow(-1); } else sideShow(last); viewLayout(); break; }
    case C_RIBBON: ribbonOpen = !ribbonOpen; regSet(L"Ribbon", ribbonOpen); layoutMain(); break;
    case C_ESC:
        if (g_full && g_tool == Tool::Select) fullScreen(false);
        else if (t->ann.index >= 0) { t->ann = {}; viewInvalidate(); }
        else if (viewHasSel()) viewClearSel();
        else if (g_tool == Tool::Select && !t->hits.empty()) { t->hits.clear(); t->hit = -1; t->needle.clear(); sideDocChanged(); viewInvalidate(); }
        else viewSetTool(Tool::Select);
        break;
    case C_COLORMORE: {
        static COLORREF cust[16];
        bool mk = g_tool == Tool::Highlight || g_tool == Tool::Area || g_tool == Tool::Note;
        CHOOSECOLORW c{sizeof c, hMain, nullptr, mk ? g_markColor : g_color, cust, CC_FULLOPEN | CC_RGBINIT, 0, nullptr, nullptr};
        if (ChooseColorW(&c)) { (mk ? g_markColor : g_color) = c.rgbResult; regSet(L"Color", (int)g_color); regSet(L"MarkColor", (int)g_markColor); updateUi(); }
        break;
    }
    case C_WIDTH: {
        static const double v[] = {.5, 1, 1.5, 2, 3, 4, 6, 8, 12};
        std::vector<MenuItem> m;
        for (int i = 0; i < 9; ++i) m.push_back({C_POPUP0 + i, pretty(v[i], v[i] == (int)v[i] ? 0 : 1) + L" pt", v[i] == g_width});
        if (int c = popup(m, below(C_WIDTH))) { g_width = v[c - C_POPUP0]; regSet(L"Width", (int)(g_width * 10)); updateUi(); }
        break;
    }
    case C_FONTSIZE: {
        static const int v[] = {8, 9, 10, 11, 12, 14, 16, 18, 20, 24, 28, 36, 48, 72};
        std::vector<MenuItem> m;
        for (int i = 0; i < 14; ++i) m.push_back({C_POPUP0 + i, std::to_wstring(v[i]) + L" pt", v[i] == g_fontSize});
        if (int c = popup(m, below(C_FONTSIZE))) { g_fontSize = v[c - C_POPUP0]; regSet(L"FontSize", (int)g_fontSize); updateUi(); }
        break;
    }
    case C_SIGN: sign(); break;
    case C_ROTL: case C_ROTR: rotate(rotateTargets(), id == C_ROTL ? 3 : 1); break;
    case C_ROTPAGES: {
        std::vector<int> v;
        std::vector<Field> r;
        std::vector<Field> dir{{Field::Combo, T(L"Hướng xoay:", L"Direction:"), L"", {T(L"Sang phải 90°", L"Right 90°"), T(L"Sang trái 90°", L"Left 90°"), T(L"Lộn ngược 180°", L"Upside down 180°")}, 0}};
        if (askRange(T(L"Xoay trang", L"Rotate pages"), rangeStr(rotateTargets()), v, T(L"Xoay", L"Rotate"), dir, &r)) rotate(v, r[1].sel == 0 ? 1 : r[1].sel == 1 ? 3 : 2);
        break;
    }
    case C_INSBLANK: { int at = targetPages().back() + 1; PtD s = t->doc->pageSize(at - 1); if (t->doc->insertBlank(at, s.x, s.y)) pagesChanged(at); break; }
    case C_INSFILE: {
        auto f = pickFiles(true, false);
        if (f.empty()) break;
        auto s = loadDoc(f[0]);
        if (!s) break;
        std::vector<int> all(s->pageCount());
        for (size_t i = 0; i < all.size(); ++i) all[i] = (int)i;
        int at = targetPages().back() + 1;
        bool ok;
        { Progress pr(T(L"Đang chèn trang", L"Inserting pages")); ok = t->doc->insertFrom(*s, all, at); }
        if (ok) pagesChanged(at); else message(T(L"Không chèn được file này.", L"Could not insert this file."), MB_ICONERROR);
        break;
    }
    case C_INSIMG: images(true); break;
    case C_DELPAGES: {
        std::vector<int> v;
        if (!askRange(T(L"Xoá trang", L"Delete pages"), rangeStr(targetPages()), v, T(L"Xoá", L"Delete"))) break;
        bool ok;
        { Progress pr(T(L"Đang xoá trang", L"Deleting pages")); ok = t->doc->deletePages(v); }
        if (!ok) { message(T(L"Phải giữ lại ít nhất một trang.", L"At least one page must remain."), MB_ICONWARNING); break; }
        pagesChanged(std::min(*std::min_element(v.begin(), v.end()), t->doc->pageCount() - 1));
        status(T(L"Đã xoá trang. Ctrl+Z để hoàn tác.", L"Pages deleted. Ctrl+Z to undo."));
        break;
    }
    case C_EXTRACT: {
        std::vector<int> v;
        if (!askRange(T(L"Trích trang ra file mới", L"Extract pages"), rangeStr(targetPages()), v, T(L"Trích", L"Extract"))) break;
        auto d = std::make_shared<Doc>();
        bool ok;
        { Progress pr(T(L"Đang trích trang", L"Extracting pages")); ok = d->createEmpty() && d->insertFrom(*t->doc, v, 0); }
        if (ok) openNew(d, baseName() + T(L" - trích", L" - extract"));
        break;
    }
    case C_SPLIT: splitRange(); break;
    case C_SPLITN: split(); break;
    case C_MERGE: merge(); break;
    case C_IMG2PDF: images(false); break;
    case C_CONT: t->cont = !t->cont; regSet(L"Continuous", t->cont); viewLayout(false); viewGoto(t->cur); break;
    case C_TWOUP: t->two = !t->two; regSet(L"TwoUp", t->two); viewLayout(false); viewGoto(t->cur); break;
    case C_VIEWROT: t->rot = (t->rot + 1) & 3; viewLayout(false); viewGoto(t->cur); break;
    case C_NIGHT: case C_SEPIA: { PageColors p = id == C_NIGHT ? PageColors::Night : PageColors::Sepia; g_pageColors = g_pageColors == p ? PageColors::Normal : p; regSet(L"PageColors", (int)g_pageColors); viewInvalidate(); sideRefresh(); updateUi(); break; }
    case C_DARKUI: g_dark = !g_dark; regSet(L"Dark", g_dark); applyTheme(); break;
    case C_READ: readAloud(); break;
    case C_EXPIMG: exportImages(); break;
    case C_OCR: {
        if (ocrBusy()) { ocrStop(); break; }
        std::vector<Field> f{{Field::Label, T(L"Đọc chữ tiếng Việt và tiếng Anh trong trang scan, rồi đặt một lớp chữ ẩn lên trên để tìm, chọn và sao chép. Hình trang giữ nguyên. Chạy ngay trên máy, không gửi file đi đâu.", L"Reads Vietnamese and English text on scanned pages and adds a hidden text layer so you can search, select and copy. Pages look the same. Runs on this computer; nothing is uploaded."), L""},
                             {Field::Edit, T(L"Trang (ví dụ 1-3, 5):", L"Pages (e.g. 1-3, 5):"), L"1-" + std::to_wstring(t->doc->pageCount())}};
        std::vector<int> v;
        while (form(hMain, T(L"Nhận dạng chữ (OCR)", L"Recognize text (OCR)"), f, T(L"Bắt đầu", L"Start"))) {
            if (parsePageRange(f[1].value, t->doc->pageCount(), v)) {
                std::sort(v.begin(), v.end());
                v.erase(std::unique(v.begin(), v.end()), v.end());
                ocrStart(t->doc, v);
                break;
            }
            message(T(L"Số trang không hợp lệ.", L"Invalid page numbers."), MB_ICONWARNING);
        }
        break;
    }
    case C_OUTLINE: makeOutline(); break;
    case C_ADDBM: bookmarkAdd(t->cur, -1, viewSelText()); break;
    case C_EXPTXT: exportText(); break;
    case C_ATTACH: attachments(); break;
    case C_FLATTEN: if (message(T(L"Gộp mọi chú thích và ô nhập liệu vào nội dung trang? Sau khi lưu sẽ không sửa riêng từng chú thích được nữa.", L"Merge all annotations and form fields into the pages? After saving they can no longer be edited."), MB_OKCANCEL | MB_ICONQUESTION) == IDOK) { { Progress pr(T(L"Đang gộp chú thích", L"Flattening")); t->doc->flatten(); } pagesChanged(t->cur); } break;
    case C_UNLOCK: {
        if (FPDF_GetSecurityHandlerRevision(t->doc->d) < 0) { message(T(L"Tài liệu này không có mật khẩu.", L"This document has no password.")); break; }
        // Chỉ chủ tài liệu (mở bằng mật khẩu chủ hoặc được phép sửa) mới gỡ được bảo vệ.
        if (!(FPDF_GetDocPermissions(t->doc->d) & 8)) { message(T(L"Hãy mở file bằng mật khẩu chủ sở hữu trước khi bỏ bảo vệ.", L"Open the file with its owner password first."), MB_ICONWARNING); break; }
        std::wstring p = pickSave(safeName(baseName()) + T(L" - bỏ mật khẩu.pdf", L" - unlocked.pdf"), L"PDF (*.pdf)\0*.pdf\0", L"pdf"), e;
        if (p.empty()) break;
        if (saveDoc(*t->doc, p, true, &e)) { remember(*t); status(T(L"Đã lưu bản không có mật khẩu.", L"Saved without a password.")); updateUi(); } else message(e, MB_ICONERROR);
        break;
    }
    case C_PROPS: properties(); break;
    case C_SETTINGS: {
        int c = popup({{C_AUTOUPD, T(L"Tự kiểm tra bản cập nhật mỗi ngày", L"Check for updates daily"), autoUpdate}, {C_PRINTFIT, T(L"Khi in: vừa khổ giấy", L"Printing: fit to paper"), printFit}, {C_ASKNAME, T(L"Hỏi tên khi thêm chú thích", L"Ask for a name when adding annotations"), g_askName}, {C_DARKUI, T(L"Giao diện tối", L"Dark theme"), g_dark},
                       {C_LANG, T(L"English interface", L"Giao diện tiếng Việt")}, {0, L""}, {C_DEFAULTAPP, T(L"Đặt làm ứng dụng PDF mặc định…", L"Set as default PDF app…")}, {C_ABOUT, T(L"Giới thiệu", L"About")}}, below(C_SETTINGS));
        if (c) cmd(c);
        break;
    }
    case C_ASKNAME: setAskName(!g_askName); break;
    case C_AUTOUPD: autoUpdate = !autoUpdate; regSet(L"AutoUpdate", autoUpdate); break;
    case C_PRINTFIT: printFit = !printFit; regSet(L"PrintFit", printFit); break;
    case C_LANG: g_english = !g_english; regSet(L"English", g_english); layoutMain(); sideLayout(); askTheme(); RedrawWindow(hMain, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN); break;
    case C_DEFAULTAPP: ShellExecuteW(hMain, L"open", L"ms-settings:defaultapps", nullptr, nullptr, SW_SHOW); break;
    case C_CLEARRECENT: recents.clear(); saveRecents(); viewInvalidate(); break;
    case C_UPDATE: if (downloading) break; status(T(L"Đang kiểm tra bản cập nhật…", L"Checking for updates…")); updateCheck(true); break;
    case C_ABOUT: message(std::wstring(APP_NAME L" " MP_VERSION_W L"\n") + T(L"Đọc, chú thích và sắp xếp PDF.\n\nDùng PDFium (BSD/Apache-2.0) và bộ icon Lucide (ISC).\nhttps://github.com/", L"Read, annotate and organize PDFs.\n\nUses PDFium (BSD/Apache-2.0) and Lucide icons (ISC).\nhttps://github.com/") + MP_REPO); break;
    }
}

// ---------------------------------------------------------------- cửa sổ

static int boxAt(const std::vector<Box>& v, int x, int y) {
    for (auto it = v.rbegin(); it != v.rend(); ++it) if (PtInRect(&it->r, {x, y})) return (int)(it - v.rbegin());
    return -1;
}
static const Box* box(const std::vector<Box>& v, int x, int y) { int i = boxAt(v, x, y); return i < 0 ? nullptr : &v[v.size() - 1 - i]; }

static LRESULT CALLBACK topProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    int x = GET_X_LPARAM(l), y = GET_Y_LPARAM(l);
    static int dragTab = -1;
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: paintTop(); return 0;
    case WM_MOUSEMOVE: {
        TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, h, 0};
        TrackMouseEvent(&t);
        const Box* b = box(topBoxes, x, y);
        int id = b ? b->id : -1;
        if (dragTab >= 0 && (w & MK_LBUTTON) && id >= B_TAB && id < B_CLOSE && id - B_TAB != dragTab && id - B_TAB < (int)tabs.size()) {
            std::swap(tabs[dragTab], tabs[id - B_TAB]);
            curTab = dragTab = id - B_TAB;
            updateUi();
        }
        if (id != topHot) { topHot = id; InvalidateRect(h, nullptr, FALSE); tip(h, b ? b->tip : L""); }
        return 0;
    }
    case WM_MOUSELEAVE: topHot = -1; InvalidateRect(h, nullptr, FALSE); return 0;
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: {
        const Box* b = box(topBoxes, x, y);
        if (!b) return 0;
        int id = b->id;
        if (id >= B_CLOSE && id < B_RIB) return 0;
        if (id >= B_TAB && id < B_CLOSE) { dragTab = id - B_TAB; SetCapture(h); if (dragTab != curTab) selectTab(dragTab); return 0; }
        if (id >= B_RIB && id < B_ZOOM) {
            if (m == WM_LBUTTONDBLCLK && id - B_RIB == ribbon) cmd(C_RIBBON);
            else { ribbon = id - B_RIB; if (!ribbonOpen) cmd(C_RIBBON); InvalidateRect(h, nullptr, FALSE); }
            return 0;
        }
        if (id == C_FILEMENU || enabled(id) || (id >= C_COLOR0 && id <= C_COLORMORE)) { HWND f = GetFocus(); PostMessageW(hMain, WM_COMMAND, id, 0); if (f != hView && f != nullptr) SetFocus(hView); }
        return 0;
    }
    case WM_LBUTTONUP: {
        dragTab = -1;
        if (GetCapture() == h) ReleaseCapture();
        const Box* b = box(topBoxes, x, y);
        if (b && b->id >= B_CLOSE && b->id < B_RIB) closeTab(b->id - B_CLOSE);
        return 0;
    }
    case WM_MBUTTONUP: { const Box* b = box(topBoxes, x, y); if (b && b->id >= B_TAB && b->id < B_RIB) closeTab(b->id >= B_CLOSE ? b->id - B_CLOSE : b->id - B_TAB); return 0; }
    }
    return DefWindowProcW(h, m, w, l);
}
static LRESULT CALLBACK pageProc(HWND h, UINT m, WPARAM w, LPARAM l, UINT_PTR, DWORD_PTR) {
    if (m == WM_KEYDOWN && w == VK_RETURN) {
        wchar_t b[16];
        GetWindowTextW(h, b, 16);
        int p = _wtoi(b);
        SetFocus(hView);
        if (p > 0) viewGoto(p - 1, 0, true);
        updateUi();
        return 0;
    }
    if (m == WM_KEYDOWN && w == VK_ESCAPE) { SetFocus(hView); updateUi(); return 0; }
    if (m == WM_CHAR && (w == 13 || w == 27)) return 0;
    if (m == WM_LBUTTONUP) { LRESULT r = DefSubclassProc(h, m, w, l); SendMessageW(h, EM_SETSEL, 0, -1); return r; }
    return DefSubclassProc(h, m, w, l);
}
static LRESULT CALLBACK statProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    int x = GET_X_LPARAM(l), y = GET_Y_LPARAM(l);
    static bool slide = false;
    static HBRUSH br = nullptr;
    auto setZoom = [&] { RECT s = sliderRect(); viewZoom(.1 * std::pow(160.0, std::clamp((x - s.left) / (double)(s.right - s.left), 0.0, 1.0))); };
    switch (m) {
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: paintStat(); return 0;
    case WM_CTLCOLOREDIT:
        if (br) DeleteObject(br);
        br = CreateSolidBrush(th.field);
        SetTextColor((HDC)w, th.text);
        SetBkColor((HDC)w, th.field);
        return (LRESULT)br;
    case WM_MOUSEMOVE: {
        if (slide) { setZoom(); return 0; }
        TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, h, 0};
        TrackMouseEvent(&t);
        const Box* b = box(statBoxes, x, y);
        int id = b ? b->id : -1;
        if (id != statHot) { statHot = id; InvalidateRect(h, nullptr, FALSE); tip(h, b ? b->tip : L""); }
        return 0;
    }
    case WM_MOUSELEAVE: statHot = -1; InvalidateRect(h, nullptr, FALSE); return 0;
    case WM_LBUTTONUP: if (slide) { slide = false; ReleaseCapture(); } return 0;
    case WM_LBUTTONDOWN: case WM_LBUTTONDBLCLK: {
        const Box* b = box(statBoxes, x, y);
        if (!b) return 0;
        if (GetFocus() == hPage) SetFocus(hView);
        if (b->id == B_SLIDER) { slide = true; SetCapture(h); setZoom(); return 0; }
        if (b->id == B_ZOOM) {
            static const int z[] = {25, 50, 75, 100, 125, 150, 200, 300, 400, 800};
            std::vector<MenuItem> v{{C_FITW, T(L"Vừa chiều ngang", L"Fit width"), tab()->fit == 1}, {C_FITP, T(L"Vừa trang", L"Fit page"), tab()->fit == 2}, {0, L""}};
            for (int i = 0; i < 10; ++i) v.push_back({C_POPUP0 + i, std::to_wstring(z[i]) + L"%"});
            POINT p{b->r.right, b->r.top};
            ClientToScreen(h, &p);
            int c = popup(v, p, true);
            if (c >= C_POPUP0) viewZoom(z[c - C_POPUP0] / 100.0); else if (c) cmd(c);
            return 0;
        }
        cmd(b->id);
        return 0;
    }
    }
    return DefWindowProcW(h, m, w, l);
}

static void onUpdate(UpdateInfo* p) {
    std::unique_ptr<UpdateInfo> u(p);
    status(L"");
    if (!u->ok) { if (u->manual) message(u->error, MB_ICONWARNING); return; }
    SYSTEMTIME st;
    GetSystemTime(&st);
    regSet(L"LastCheck", st.wYear * 10000 + st.wMonth * 100 + st.wDay);
    if (!u->newer) { if (u->manual) message(T(L"Bạn đang dùng bản mới nhất (", L"You have the latest version (") + std::wstring(MP_VERSION_W L").")); return; }
    if (!IsWindowEnabled(hMain) || downloading) return;
    std::wstring n = u->notes.substr(0, 1200);
    if (message(T(L"Đã có bản ", L"Version ") + u->version + T(L" (đang dùng " MP_VERSION_W L").\n\n", L" is available (you have " MP_VERSION_W L").\n\n") + n + T(L"\n\nTải và cài ngay?", L"\n\nDownload and install now?"), MB_YESNO | MB_ICONQUESTION) != IDYES) return;
    downloading = true;
    statusJob(C_UPDATE, T(L"Đang tải bản cập nhật", L"Downloading the update"), 0);
    updateDownload(*u);
}
static void onDownload(WPARAM w, wchar_t* s) {
    if (w <= 100) { statusJob(C_UPDATE, T(L"Đang tải bản cập nhật", L"Downloading the update"), w / 100.0); return; }
    std::wstring v = s ? s : L"";
    free(s);
    downloading = false;
    statusJob(C_UPDATE, L"", 0);
    if (w == 102) { message(v, MB_ICONERROR); return; }
    if (message(T(L"Đã tải xong. Phần mềm sẽ đóng để cài bản mới rồi tự mở lại.", L"Download complete. The app will close, install the update and reopen."), MB_OKCANCEL) != IDOK) return;
    pendingInstaller = v;
    SendMessageW(hMain, WM_CLOSE, 0, 0);
    if (IsWindow(hMain)) pendingInstaller.clear();
}

static LRESULT CALLBACK mainProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    switch (m) {
    case WM_SIZE: if (hView && w != SIZE_MINIMIZED) layoutMain(); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_SETFOCUS: SetFocus(hView); return 0;
    case WM_COMMAND: if (!l) cmd(LOWORD(w)); return 0;
    case WM_GETMINMAXINFO: ((MINMAXINFO*)l)->ptMinTrackSize = {S(560), S(400)}; return 0;
    case WM_DPICHANGED: {
        uiDpi(HIWORD(w));
        RECT* r = (RECT*)l;
        SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
        SendMessageW(hPage, WM_SETFONT, (WPARAM)font(F_UI), TRUE);
        layoutMain();
        sideLayout();
        viewLayout();
        return 0;
    }
    case WM_DROPFILES: {
        HDROP d = (HDROP)w;
        std::vector<std::wstring> v;
        for (UINT i = 0, n = DragQueryFileW(d, 0xFFFFFFFF, nullptr, 0); i < n; ++i) {
            std::wstring s(DragQueryFileW(d, i, nullptr, 0) + 1, 0);
            DragQueryFileW(d, i, s.data(), (UINT)s.size());
            v.push_back(s.c_str());
        }
        DragFinish(d);
        SetForegroundWindow(h);
        openMany(v);
        return 0;
    }
    case WM_COPYDATA: {
        auto* c = (COPYDATASTRUCT*)l;
        if (c->dwData != 0x4D50 || c->cbData < 2 || c->cbData > 1 << 20) return FALSE;
        auto* s = new std::wstring((const wchar_t*)c->lpData, c->cbData / 2);
        PostMessageW(h, WM_APP_OPENFILES, 0, (LPARAM)s);
        return TRUE;
    }
    case WM_APP_OPENFILES: {
        std::unique_ptr<std::wstring> s((std::wstring*)l);
        if (IsIconic(h)) ShowWindow(h, SW_RESTORE);
        SetForegroundWindow(h);
        if (!IsWindowEnabled(h)) return 0;
        std::vector<std::wstring> v;
        for (size_t a = 0; a < s->size();) { size_t e = s->find(L'\n', a); if (e == std::wstring::npos) e = s->size(); if (e > a) v.push_back(s->substr(a, e - a)); a = e + 1; }
        openMany(v);
        return 0;
    }
    case WM_APP_SCAN: sideScanDone((ScanDone*)l); return 0;
    case WM_APP_UPDATE: onUpdate((UpdateInfo*)l); return 0;
    case WM_APP_DOWNLOAD: onDownload(w, (wchar_t*)l); return 0;
    case WM_APP_ASK: askMessage(l); return 0;
    case WM_APP_OCR:
        if (auto d = ocrMessage(w, l)) {
            if (tab() && tab()->doc == d) { viewClearSel(); viewInvalidate(); sideCurPage(); }
            updateUi();
        }
        return 0;
    case WM_APP_SPEECH: {
        SPEVENT e;
        bool end = false;
        while (voice && voice->GetEvents(1, &e, nullptr) == S_OK) end = end || e.eEventId == SPEI_END_INPUT_STREAM;
        if (end && speakPage >= 0) { ++speakPage; speakNext(); }
        return 0;
    }
    case WM_TIMER:
        if (w == 3) { KillTimer(h, 3); statusText.clear(); InvalidateRect(hStat, nullptr, FALSE); }
        if (w == 6) { if (std::any_of(jobs.begin(), jobs.end(), [](const JobBar& j) { return j.frac <= 0; })) InvalidateRect(hStat, nullptr, FALSE); else KillTimer(h, 6); }
        else if (w == 4) { KillTimer(h, 4); updateCheck(false); }
        else if (auto it = formTimers.find((int)w); it != formTimers.end()) { PdfLock k; it->second.first((int)w); }
        else KillTimer(h, w);
        return 0;
    case WM_QUERYENDSESSION: for (auto& t : tabs) if (t->doc->modified()) return closeAll(); return TRUE;
    case WM_CLOSE: {
        if (g_full) fullScreen(false);
        WINDOWPLACEMENT p{sizeof p};
        GetWindowPlacement(h, &p);
        RegSetKeyValueW(HKEY_CURRENT_USER, L"Software\\MinhPDF", L"Window", REG_BINARY, &p, sizeof p);
        if (!closeAll()) return 0;
        DestroyWindow(h);
        return 0;
    }
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}

static HWND makeWindows() {
    auto reg = [](const wchar_t* n, WNDPROC p, UINT st = 0) {
        WNDCLASSW c{};
        c.style = st;
        c.lpfnWndProc = p;
        c.hInstance = g_inst;
        c.lpszClassName = n;
        c.hCursor = LoadCursor(nullptr, IDC_ARROW);
        c.hIcon = LoadIconW(g_inst, MAKEINTRESOURCEW(1));
        RegisterClassW(&c);
    };
    reg(L"MinhPDFMain", mainProc);
    reg(L"MinhPDFTop", topProc, CS_DBLCLKS);
    reg(L"MinhPDFStat", statProc, CS_DBLCLKS);
    viewRegister();
    sideRegister();
    hMain = CreateWindowExW(WS_EX_ACCEPTFILES, L"MinhPDFMain", APP_NAME, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT, S(1180), S(780), nullptr, nullptr, g_inst, nullptr);
    if (HMODULE u = GetModuleHandleW(L"user32")) {
        auto f = (UINT(WINAPI*)(HWND))(void*)GetProcAddress(u, "GetDpiForWindow");
        if (f) { int d = (int)f(hMain); if (d && d != g_dpi) uiDpi(d); }
    }
    auto child = [&](const wchar_t* c, DWORD st) { return CreateWindowExW(0, c, L"", WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN | st, 0, 0, 10, 10, hMain, nullptr, g_inst, nullptr); };
    hTop = child(L"MinhPDFTop", 0);
    hStat = child(L"MinhPDFStat", 0);
    hSide = child(L"MinhPDFSide", WS_VSCROLL);
    hView = child(L"MinhPDFView", WS_VSCROLL | WS_HSCROLL);
    hPage = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | ES_CENTER | ES_NUMBER, 0, 0, 10, 10, hStat, nullptr, g_inst, nullptr);
    SetWindowSubclass(hPage, pageProc, 1, 0);
    SendMessageW(hPage, WM_SETFONT, (WPARAM)font(F_UI), 0);
    return hMain;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int show) {
    g_inst = inst;
    SetDllDirectoryW(L"");
    int n = 0;
    LPWSTR* a = CommandLineToArgvW(GetCommandLineW(), &n);
    std::wstring files;
    for (int i = 1; i < n; ++i) {
        if (a[i][0] == L'/' || !a[i][0]) continue;
        wchar_t f[4096];
        if (GetFullPathNameW(a[i], 4096, f, nullptr)) files += std::wstring(f) + L"\n";
    }
    LocalFree(a);
    HANDLE mx = CreateMutexW(nullptr, FALSE, L"Local\\MinhPDF.Instance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND w = nullptr;
        for (int i = 0; i < 40 && !(w = FindWindowW(L"MinhPDFMain", nullptr)); ++i) Sleep(100);
        if (w) {
            DWORD pid;
            GetWindowThreadProcessId(w, &pid);
            AllowSetForegroundWindow(pid);
            files += L"\n";
            COPYDATASTRUCT c{0x4D50, (DWORD)files.size() * 2, files.data()};
            SendMessageW(w, WM_COPYDATA, 0, (LPARAM)&c);
            return 0;
        }
    }
    DisableProcessWindowsGhosting();  // đã có thanh tiến trình, không để Windows phủ trắng cửa sổ khi đang bận
    OleInitialize(nullptr);
    INITCOMMONCONTROLSEX ic{sizeof ic, ICC_WIN95_CLASSES};
    InitCommonControlsEx(&ic);
    uiInit();
    HDC dc = GetDC(nullptr);
    uiDpi(GetDeviceCaps(dc, LOGPIXELSX));
    ReleaseDC(nullptr, dc);
    g_english = regInt(L"English", PRIMARYLANGID(GetUserDefaultUILanguage()) != LANG_VIETNAMESE && regInt(L"English", -1) == 1);
    g_dark = regInt(L"Dark", 0);
    setTheme(g_dark);
    autoUpdate = regInt(L"AutoUpdate", 1);
    g_askName = regInt(L"AskName", 1);
    printFit = regInt(L"PrintFit", 1);
    ribbonOpen = regInt(L"Ribbon", 1);
    g_sidePanel = std::clamp(regInt(L"SidePanel", 0), -1, 4);
    g_sideWidth = std::clamp(regInt(L"SideWidth", 230), 170, 600);
    g_pageColors = (PageColors)std::clamp(regInt(L"PageColors", 0), 0, 2);
    g_color = (COLORREF)regInt(L"Color", (int)g_color);
    g_markColor = (COLORREF)regInt(L"MarkColor", (int)g_markColor);
    g_width = std::clamp(regInt(L"Width", 20) / 10.0, .5, 12.0);
    g_fontSize = std::clamp(regInt(L"FontSize", 14), 6, 96);
    loadRecents();
    pdfInit();
    makeWindows();
    applyTheme();
    rendererStart();
    static const ACCEL ac[] = {
        {FCONTROL | FVIRTKEY, 'O', C_OPEN}, {FCONTROL | FVIRTKEY, 'S', C_SAVE}, {FCONTROL | FSHIFT | FVIRTKEY, 'S', C_SAVEAS}, {FCONTROL | FVIRTKEY, 'P', C_PRINT}, {FCONTROL | FVIRTKEY, 'W', C_CLOSE}, {FCONTROL | FVIRTKEY, VK_F4, C_CLOSE},
        {FCONTROL | FVIRTKEY, 'Z', C_UNDO}, {FCONTROL | FVIRTKEY, 'Y', C_REDO}, {FCONTROL | FSHIFT | FVIRTKEY, 'Z', C_REDO}, {FCONTROL | FVIRTKEY, 'C', C_COPY}, {FCONTROL | FVIRTKEY, 'A', C_SELALL}, {FVIRTKEY, VK_DELETE, C_DELETE},
        {FCONTROL | FVIRTKEY, 'F', C_FIND}, {FVIRTKEY, VK_F3, C_FINDNEXT}, {FSHIFT | FVIRTKEY, VK_F3, C_FINDPREV}, {FCONTROL | FVIRTKEY, VK_OEM_PLUS, C_ZOOMIN}, {FCONTROL | FVIRTKEY, VK_ADD, C_ZOOMIN}, {FCONTROL | FVIRTKEY, VK_OEM_MINUS, C_ZOOMOUT}, {FCONTROL | FVIRTKEY, VK_SUBTRACT, C_ZOOMOUT},
        {FCONTROL | FVIRTKEY, '0', C_FITP}, {FCONTROL | FVIRTKEY, '1', C_ACTUAL}, {FCONTROL | FVIRTKEY, '2', C_FITW}, {FCONTROL | FVIRTKEY, 'G', C_GOTO}, {FCONTROL | FVIRTKEY, VK_TAB, C_NEXTTAB}, {FCONTROL | FSHIFT | FVIRTKEY, VK_TAB, C_PREVTAB},
        {FVIRTKEY, VK_F11, C_FULL}, {FCONTROL | FVIRTKEY, 'B', C_SIDEBAR}, {FCONTROL | FSHIFT | FVIRTKEY, 'B', C_ADDBM}, {FCONTROL | FVIRTKEY, VK_F1, C_RIBBON}, {FVIRTKEY, VK_ESCAPE, C_ESC}, {FCONTROL | FVIRTKEY, 'D', C_PROPS},
        {FVIRTKEY, 'V', (WORD)TL(Select)}, {FVIRTKEY, 'H', (WORD)TL(Hand)}};
    accel = CreateAcceleratorTableW((LPACCEL)ac, sizeof ac / sizeof *ac);
    WINDOWPLACEMENT wp{};
    DWORD z = sizeof wp;
    if (!RegGetValueW(HKEY_CURRENT_USER, L"Software\\MinhPDF", L"Window", RRF_RT_REG_BINARY, nullptr, &wp, &z) && z == sizeof wp && wp.length == sizeof wp && MonitorFromRect(&wp.rcNormalPosition, MONITOR_DEFAULTTONULL)) {
        if (wp.showCmd == SW_SHOWMINIMIZED) wp.showCmd = SW_SHOWNORMAL;
        SetWindowPlacement(hMain, &wp);
    } else ShowWindow(hMain, show == SW_HIDE ? SW_SHOWNORMAL : show);
    sideLayout();
    layoutMain();
    updateUi();
    if (!files.empty()) PostMessageW(hMain, WM_APP_OPENFILES, 0, (LPARAM) new std::wstring(files));
    SYSTEMTIME st;
    GetSystemTime(&st);
    if (autoUpdate && regInt(L"LastCheck", 0) != st.wYear * 10000 + st.wMonth * 100 + st.wDay) SetTimer(hMain, 4, 4000, nullptr);

    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) {
        if (m.message == WM_KEYDOWN || m.message == WM_SYSKEYDOWN) {
            wchar_t c[16] = L"";
            HWND f = GetFocus();
            GetClassNameW(f, c, 16);
            bool ctrl = GetKeyState(VK_CONTROL) < 0, edit = !_wcsicmp(c, L"Edit") || !_wcsnicmp(c, L"RICHEDIT", 8);
            // Trong ô nhập chữ, chỉ nhận phím tắt không trùng thao tác soạn thảo.
            bool own = edit && (!ctrl ? m.wParam < VK_F1 || m.wParam > VK_F12 : wcschr(L"CAZYXV", (wchar_t)m.wParam) != nullptr);
            bool inForm = f == hView && tab() && tab()->doc->focusPage >= 0;
            if (inForm && viewFormKey(m.message, m.wParam)) { if (!ctrl) TranslateMessage(&m); continue; }
            if (!own && !(inForm && !ctrl && (m.wParam < VK_F1 || m.wParam > VK_F12)) && TranslateAcceleratorW(hMain, accel, &m)) continue;
            if (inForm) { TranslateMessage(&m); continue; }
        }
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }
    askStop();
    ocrStop();
    rendererStop();
    if (voice) voice->Release();
    if (!pendingInstaller.empty()) {
        if (mx) CloseHandle(mx);
        ShellExecuteW(nullptr, L"open", pendingInstaller.c_str(), L"/S /RELAUNCH", nullptr, SW_SHOWNORMAL);
    }
    ExitProcess(0);  // bỏ qua huỷ biến toàn cục của các luồng tách rời
}
