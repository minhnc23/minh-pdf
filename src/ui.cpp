// Tiện ích giao diện: màu, chữ, icon, hộp thoại, ảnh, clipboard, registry.
#include "app.h"
#include <windowsx.h>
#include <commdlg.h>
#include <dwmapi.h>
#include <gdiplus.h>
#include <shlobj.h>
#include <uxtheme.h>
#include <wincodec.h>
#include <algorithm>
#include <cmath>

Theme th;
bool g_dark = false, g_english = false;
HINSTANCE g_inst;
int g_dpi = 96;
static HFONT fonts[F_COUNT];
static HWND hTip;
static ULONG_PTR gdip;

HFONT font(FontId f) { return fonts[f]; }
void uiInit() {
    Gdiplus::GdiplusStartupInput in;
    Gdiplus::GdiplusStartup(&gdip, &in, nullptr);
}
void uiDpi(int dpi) {
    g_dpi = dpi;
    const struct { double size; int weight; } spec[] = {{12, 400}, {12, 600}, {11, 400}, {22, 600}};
    for (int i = 0; i < F_COUNT; ++i) {
        if (fonts[i]) DeleteObject(fonts[i]);
        fonts[i] = CreateFontW(-S(spec[i].size), 0, 0, 0, spec[i].weight, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    }
}
void setTheme(bool dark) {
    g_dark = dark;
    if (dark) th = {RGB(32, 34, 38), RGB(43, 46, 52), RGB(232, 234, 238), RGB(158, 163, 172), RGB(62, 66, 74), RGB(58, 62, 70), RGB(48, 72, 112), RGB(110, 160, 255), RGB(16, 24, 40), RGB(24, 25, 28), RGB(28, 30, 34)};
    else th = {RGB(236, 239, 243), RGB(252, 252, 253), RGB(32, 36, 44), RGB(104, 111, 124), RGB(218, 222, 229), RGB(235, 239, 246), RGB(219, 231, 253), RGB(29, 91, 214), RGB(255, 255, 255), RGB(214, 219, 226), RGB(255, 255, 255)};
}
void themeWindow(HWND h) {
    BOOL d = g_dark;
    DwmSetWindowAttribute(h, 20, &d, sizeof d);
}
void fill(HDC dc, const RECT& r, COLORREF c) {
    SetBkColor(dc, c);
    ExtTextOutW(dc, 0, 0, ETO_OPAQUE, &r, nullptr, 0, nullptr);
}
static Gdiplus::Color gc(COLORREF c, int a = 255) { return Gdiplus::Color((BYTE)a, GetRValue(c), GetGValue(c), GetBValue(c)); }
void roundRect(HDC dc, const RECT& r, int rad, COLORREF f, int alpha, COLORREF line) {
    using namespace Gdiplus;
    Graphics g(dc);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    float x = (float)r.left, y = (float)r.top, w = (float)(r.right - r.left), h = (float)(r.bottom - r.top), d = (float)std::max(1, rad * 2);
    if (line != CLR_INVALID) { x += .5f; y += .5f; w -= 1; h -= 1; }
    GraphicsPath p;
    if (rad > 0) {
        p.AddArc(x, y, d, d, 180, 90); p.AddArc(x + w - d, y, d, d, 270, 90);
        p.AddArc(x + w - d, y + h - d, d, d, 0, 90); p.AddArc(x, y + h - d, d, d, 90, 90);
        p.CloseFigure();
    } else p.AddRectangle(RectF(x, y, w, h));
    if (f != CLR_INVALID) { SolidBrush b(gc(f, alpha)); g.FillPath(&b, &p); }
    if (line != CLR_INVALID) { Pen n(gc(line), 1); g.DrawPath(&n, &p); }
}
void icon(HDC dc, int id, int x, int y, int size, COLORREF c) {
    if (id < 0) return;
    using namespace Gdiplus;
    Graphics g(dc);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    float k = size / 24.f;
    GraphicsPath p;
    float cx = 0, cy = 0;
    auto num = [](const char*& s) { char* e; float v = strtof(s, &e); s = e; return v; };
    for (const char* s = kIcons[id]; *s;) {
        char m = *s++;
        if (m == 'Z') { p.CloseFigure(); continue; }
        float v[6];
        int n = m == 'C' ? 6 : 2;
        for (int i = 0; i < n; ++i) v[i] = num(s) * k + (i & 1 ? y : x);
        if (m == 'M') p.StartFigure();
        // Chấm tròn trong Lucide là đoạn thẳng rất ngắn; kéo dài để đầu bút tròn hiện ra.
        else if (m == 'L') p.AddLine(cx, cy, v[0] == cx && v[1] == cy ? v[0] + .01f : v[0], v[1]);
        else p.AddBezier(cx, cy, v[0], v[1], v[2], v[3], v[4], v[5]);
        cx = v[n - 2];
        cy = v[n - 1];
    }
    Pen pen(gc(c), std::max(1.f, 1.75f * k));
    pen.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
    pen.SetLineJoin(LineJoinRound);
    g.DrawPath(&pen, &p);
}
void text(HDC dc, const std::wstring& s, RECT r, COLORREF c, FontId f, UINT fmt) {
    HGDIOBJ o = SelectObject(dc, fonts[f]);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, c);
    DrawTextW(dc, s.c_str(), (int)s.size(), &r, fmt);
    SelectObject(dc, o);
}
int textWidth(const std::wstring& s, FontId f) {
    HDC dc = GetDC(nullptr);
    HGDIOBJ o = SelectObject(dc, fonts[f]);
    SIZE z{};
    GetTextExtentPoint32W(dc, s.c_str(), (int)s.size(), &z);
    SelectObject(dc, o);
    ReleaseDC(nullptr, dc);
    return z.cx;
}
BackBuffer::BackBuffer(HWND w) : h(w) {
    win = BeginPaint(w, &ps);
    GetClientRect(w, &rc);
    dc = CreateCompatibleDC(win);
    bm = CreateCompatibleBitmap(win, std::max(1L, rc.right), std::max(1L, rc.bottom));
    old = SelectObject(dc, bm);
}
BackBuffer::~BackBuffer() {
    BitBlt(win, 0, 0, rc.right, rc.bottom, dc, 0, 0, SRCCOPY);
    SelectObject(dc, old);
    DeleteObject(bm);
    DeleteDC(dc);
    EndPaint(h, &ps);
}

void tip(HWND w, const std::wstring& s) {
    static std::wstring cur;
    static HWND curW;
    if (!hTip) {
        hTip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_NOPREFIX | TTS_ALWAYSTIP, 0, 0, 0, 0, hMain, nullptr, g_inst, nullptr);
        SendMessageW(hTip, TTM_SETMAXTIPWIDTH, 0, S(360));
        for (HWND x : {hTop, hSide, hView, hStat}) {
            TTTOOLINFOW t{TTTOOLINFOW_V1_SIZE, TTF_IDISHWND | TTF_SUBCLASS, hMain, (UINT_PTR)x};
            t.lpszText = (LPWSTR)L"";
            SendMessageW(hTip, TTM_ADDTOOLW, 0, (LPARAM)&t);
        }
    }
    if (s == cur && w == curW) return;
    cur = s;
    curW = w;
    SendMessageW(hTip, TTM_POP, 0, 0);
    TTTOOLINFOW t{TTTOOLINFOW_V1_SIZE, TTF_IDISHWND | TTF_SUBCLASS, hMain, (UINT_PTR)w};
    t.lpszText = (LPWSTR)cur.c_str();
    SendMessageW(hTip, TTM_UPDATETIPTEXTW, 0, (LPARAM)&t);
}
void drawBar(HDC dc, RECT r, double f) {
    const int w = r.right - r.left, rad = (r.bottom - r.top) / 2;
    roundRect(dc, r, rad, th.line);
    int a = 0, b = (int)(w * std::clamp(f, 0.0, 1.0));
    if (f < 0) {
        double k = (GetTickCount64() % 1600) / 1600.0 * 1.3 - .3;
        a = std::max(0, (int)(w * k));
        b = std::min(w, (int)(w * (k + .3)));
    }
    if (b - a > rad) roundRect(dc, {r.left + a, r.top, r.left + b, r.bottom}, rad, th.accent);
}
int message(const std::wstring& s, UINT f) { ProgressPause pause; return MessageBoxW(hMain, s.c_str(), APP_NAME, f); }

int popup(const std::vector<MenuItem>& items, POINT p, bool right) {
    HMENU m = CreatePopupMenu();
    for (auto& i : items) {
        if (i.label.empty()) AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
        else AppendMenuW(m, MF_STRING | (i.checked ? MF_CHECKED : 0) | (i.enabled ? 0 : MF_GRAYED), i.cmd, i.label.c_str());
    }
    int r = TrackPopupMenu(m, TPM_RETURNCMD | (right ? TPM_RIGHTALIGN : 0), p.x, p.y, 0, hMain, nullptr);
    DestroyMenu(m);
    return r;
}

// ---------------------------------------------------------------- hộp thoại động

struct FormState { std::vector<Field>* f; std::vector<HWND> ctl; bool done = false, ok = false, ready = false; };
static std::wstring windowText(HWND c) {
    std::wstring s(GetWindowTextLengthW(c) + 1, 0);
    s.resize(GetWindowTextW(c, s.data(), (int)s.size()));
    return s;
}
static LRESULT CALLBACK formProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    auto* s = (FormState*)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (m == WM_COMMAND && s && HIWORD(w) == BN_CLICKED && (LOWORD(w) == IDOK || LOWORD(w) == IDCANCEL)) {
        s->ok = LOWORD(w) == IDOK;
        if (s->ok)
            for (size_t i = 0; i < s->ctl.size(); ++i) {
                Field& f = (*s->f)[i];
                HWND c = s->ctl[i];
                if (f.type == Field::Check) f.sel = SendMessageW(c, BM_GETCHECK, 0, 0) == BST_CHECKED;
                else if (f.type == Field::Combo) f.sel = (int)SendMessageW(c, CB_GETCURSEL, 0, 0);
                else if (f.type != Field::Label) f.value = windowText(c);
            }
        s->done = true;
        return 0;
    }
    if (m == WM_COMMAND && s && s->ready && HIWORD(w) == EN_CHANGE) {
        s->ready = false;  // các thay đổi do phần mềm ghi vào ô không tính là người dùng sửa
        std::vector<std::wstring> v;
        for (size_t i = 0; i < s->ctl.size(); ++i) {
            v.push_back(windowText(s->ctl[i]));
            if (s->ctl[i] == (HWND)l) (*s->f)[i].touched = true;
        }
        for (size_t i = 0; i < s->ctl.size(); ++i)
            if (Field& f = (*s->f)[i]; f.derive && !f.touched) SetWindowTextW(s->ctl[i], f.derive(v).c_str());
        s->ready = true;
        return 0;
    }
    if (m == WM_COMMAND && s && HIWORD(w) == BN_CLICKED && LOWORD(w) >= 1000 && LOWORD(w) - 1000u < s->ctl.size()) {
        std::wstring d = pickFolder((*s->f)[LOWORD(w) - 1000].label, h);
        if (!d.empty()) SetWindowTextW(s->ctl[LOWORD(w) - 1000], d.c_str());
        return 0;
    }
    if (m == WM_CLOSE && s) { s->done = true; return 0; }
    if (m == WM_CTLCOLORSTATIC) { SetBkMode((HDC)w, TRANSPARENT); return (LRESULT)GetSysColorBrush(COLOR_WINDOW); }
    return DefWindowProcW(h, m, w, l);
}
bool form(HWND owner, const std::wstring& title, std::vector<Field>& fs, const std::wstring& okText, const std::wstring& cancelText) {
    static bool reg = false;
    if (!reg) {
        WNDCLASSW c{};
        c.lpfnWndProc = formProc;
        c.hInstance = g_inst;
        c.lpszClassName = L"MinhPDFForm";
        c.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
        c.hCursor = LoadCursor(nullptr, IDC_ARROW);
        RegisterClassW(&c);
        reg = true;
    }
    ProgressPause pause;
    FormState st;
    st.f = &fs;
    int W = S(std::any_of(fs.begin(), fs.end(), [](const Field& f) { return f.rows > 0; }) ? 620 : 420), pad = S(18), y = pad, cw = W - pad * 2;
    HWND h = CreateWindowExW(WS_EX_DLGMODALFRAME, L"MinhPDFForm", title.c_str(), WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN, 0, 0, W, 100, owner, nullptr, g_inst, nullptr);
    SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)&st);
    auto add = [&](const wchar_t* cls, const std::wstring& t, DWORD style, int x, int yy, int w, int hh, int id, DWORD ex = 0) {
        HWND c = CreateWindowExW(ex, cls, t.c_str(), WS_CHILD | WS_VISIBLE | style, x, yy, w, hh, h, (HMENU)(INT_PTR)id, g_inst, nullptr);
        SendMessageW(c, WM_SETFONT, (WPARAM)fonts[F_UI], 0);
        return c;
    };
    auto measure = [&](const std::wstring& t) {
        HDC dc = GetDC(h);
        HGDIOBJ o = SelectObject(dc, fonts[F_UI]);
        RECT r{0, 0, cw, 0};
        DrawTextW(dc, t.c_str(), -1, &r, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
        SelectObject(dc, o);
        ReleaseDC(h, dc);
        return (int)r.bottom + S(2);
    };
    HWND first = nullptr;
    int id = 100;
    for (auto& f : fs) {
        if (f.type != Field::Check && !f.label.empty()) {
            int lh = measure(f.label);
            HWND lab = add(L"STATIC", f.label, SS_NOPREFIX, pad, y, cw, lh, -1);
            y += lh + S(4);
            if (f.type == Field::Label) { st.ctl.push_back(lab); y += S(8); continue; }
        }
        HWND c = nullptr;
        if (f.type == Field::Check) {
            c = add(L"BUTTON", f.label, BS_AUTOCHECKBOX | WS_TABSTOP, pad, y, cw, S(22), id);
            SendMessageW(c, BM_SETCHECK, f.sel ? BST_CHECKED : BST_UNCHECKED, 0);
            y += S(30);
        } else if (f.type == Field::Combo) {
            c = add(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, pad, y, cw, S(240), id);
            for (auto& o : f.options) SendMessageW(c, CB_ADDSTRING, 0, (LPARAM)o.c_str());
            SendMessageW(c, CB_SETCURSEL, f.sel, 0);
            y += S(38);
        } else {
            bool multi = f.type == Field::Multi, dir = f.type == Field::Folder;
            int hh = multi ? S(f.rows ? f.rows * 17 : 120) : S(26);
            c = add(L"EDIT", f.value, WS_TABSTOP | (multi ? ES_MULTILINE | ES_WANTRETURN | ES_AUTOVSCROLL | WS_VSCROLL : ES_AUTOHSCROLL) | (f.type == Field::Pass ? ES_PASSWORD : 0), pad, y, dir ? cw - S(88) : cw, hh, id, WS_EX_CLIENTEDGE);
            if (dir) add(L"BUTTON", T(L"Chọn…", L"Browse…"), WS_TABSTOP, pad + cw - S(80), y, S(80), hh, 1000 + (int)st.ctl.size());
            SendMessageW(c, EM_SETLIMITTEXT, 0, 0);
            SendMessageW(c, EM_SETSEL, 0, f.rows ? 0 : -1);  // danh sách dài: không bôi đen sẵn kẻo gõ nhầm là mất
            y += hh + S(12);
        }
        if (!first) first = c;
        st.ctl.push_back(c);
        ++id;
    }
    y += S(4);
    int bw = S(96), bh = S(30);
    HWND okb = add(L"BUTTON", okText, BS_DEFPUSHBUTTON | WS_TABSTOP, W - pad - bw * 2 - S(8), y, bw, bh, IDOK);
    add(L"BUTTON", cancelText.empty() ? T(L"Huỷ", L"Cancel") : cancelText, WS_TABSTOP, W - pad - bw, y, bw, bh, IDCANCEL);
    y += bh + pad;
    RECT r{0, 0, W, y}, o{};
    AdjustWindowRectEx(&r, WS_POPUP | WS_CAPTION | WS_SYSMENU, FALSE, WS_EX_DLGMODALFRAME);
    GetWindowRect(owner, &o);
    SetWindowPos(h, nullptr, (o.left + o.right - (r.right - r.left)) / 2, std::max(0L, (o.top + o.bottom - (r.bottom - r.top)) / 2), r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_SHOWWINDOW);
    EnableWindow(owner, FALSE);
    st.ready = true;
    SetFocus(first ? first : okb);
    MSG m;
    while (!st.done && GetMessageW(&m, nullptr, 0, 0) > 0) {
        if (m.message == WM_KEYDOWN && m.wParam == VK_RETURN && GetKeyState(VK_CONTROL) < 0) { SendMessageW(h, WM_COMMAND, IDOK, 0); continue; }
        if (!IsDialogMessageW(h, &m)) { TranslateMessage(&m); DispatchMessageW(&m); }
    }
    EnableWindow(owner, TRUE);
    DestroyWindow(h);
    SetForegroundWindow(owner);
    RedrawWindow(owner, nullptr, nullptr, RDW_UPDATENOW | RDW_ALLCHILDREN);  // xoá vết hộp thoại trước khi bắt đầu việc nặng
    return st.ok;
}

std::vector<std::wstring> pickFiles(bool pdf, bool multi) {
    std::vector<std::wstring> v;
    std::vector<wchar_t> b(65536);
    OPENFILENAMEW o{sizeof o};
    o.hwndOwner = hMain;
    o.lpstrFilter = pdf ? L"PDF (*.pdf)\0*.pdf\0" : L"Ảnh (*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.tif;*.tiff)\0*.png;*.jpg;*.jpeg;*.bmp;*.gif;*.tif;*.tiff\0";
    o.lpstrFile = b.data();
    o.nMaxFile = (DWORD)b.size();
    o.Flags = OFN_EXPLORER | OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR | (multi ? OFN_ALLOWMULTISELECT : 0);
    if (!GetOpenFileNameW(&o)) return v;
    std::wstring dir = b.data();
    const wchar_t* p = b.data() + dir.size() + 1;
    if (!*p) v.push_back(dir);
    if (!dir.empty() && dir.back() != L'\\') dir += L'\\';
    for (; *p; p += wcslen(p) + 1) v.push_back(dir + p);
    return v;
}
std::wstring pickSave(const std::wstring& name, const wchar_t* filter, const wchar_t* ext) {
    std::vector<wchar_t> b(4096);
    wcsncpy(b.data(), name.c_str(), b.size() - 1);
    OPENFILENAMEW o{sizeof o};
    o.hwndOwner = hMain;
    o.lpstrFilter = filter;
    o.lpstrFile = b.data();
    o.nMaxFile = (DWORD)b.size();
    o.lpstrDefExt = ext;
    o.Flags = OFN_EXPLORER | OFN_OVERWRITEPROMPT | OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST;
    return GetSaveFileNameW(&o) ? b.data() : L"";
}
std::wstring pickFolder(const std::wstring& title, HWND owner) {
    BROWSEINFOW b{};
    b.hwndOwner = owner ? owner : hMain;
    b.lpszTitle = title.c_str();
    b.ulFlags = BIF_NEWDIALOGSTYLE | BIF_RETURNONLYFSDIRS;
    wchar_t p[MAX_PATH] = L"";
    if (PIDLIST_ABSOLUTE id = SHBrowseForFolderW(&b)) {
        SHGetPathFromIDListW(id, p);
        CoTaskMemFree(id);
    }
    return p;
}

// ---------------------------------------------------------------- ảnh

template <class Q> struct Com {
    Q* p = nullptr;
    ~Com() { if (p) p->Release(); }
    Q** operator&() { return &p; }
    Q* operator->() { return p; }
};
bool isImageFile(const std::wstring& f) {
    size_t d = f.find_last_of(L'.');
    if (d == std::wstring::npos) return false;
    for (const wchar_t* e : {L"png", L"jpg", L"jpeg", L"bmp", L"gif", L"tif", L"tiff"}) if (!_wcsicmp(f.c_str() + d + 1, e)) return true;
    return false;
}
int imageFrames(const std::wstring& f) {
    Com<IWICImagingFactory> w;
    Com<IWICBitmapDecoder> d;
    UINT n = 0;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_IWICImagingFactory, (void**)&w)) ||
        FAILED(w->CreateDecoderFromFilename(f.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &d)) || FAILED(d->GetFrameCount(&n))) return 0;
    GUID c{};
    d->GetContainerFormat(&c);
    return c == GUID_ContainerFormatTiff ? (int)n : std::min(1, (int)n);  // ảnh GIF động chỉ lấy khung đầu
}
bool loadImage(const std::wstring& f, Pixels& out, int* orient, bool metaOnly, int frame) {
    Com<IWICImagingFactory> w;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_IWICImagingFactory, (void**)&w))) return false;
    Com<IWICBitmapDecoder> d;
    Com<IWICBitmapFrameDecode> fr;
    if (FAILED(w->CreateDecoderFromFilename(f.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &d)) || FAILED(d->GetFrame(frame, &fr))) return false;
    UINT W, H;
    fr->GetSize(&W, &H);
    out.w = W;
    out.h = H;
    int o = 1;
    Com<IWICMetadataQueryReader> q;
    if (SUCCEEDED(fr->GetMetadataQueryReader(&q))) {
        PROPVARIANT v;
        PropVariantInit(&v);
        if (SUCCEEDED(q->GetMetadataByName(L"/app1/ifd/{ushort=274}", &v)) && v.vt == VT_UI2) o = v.uiVal;
        PropVariantClear(&v);
    }
    if (orient) *orient = o;
    if (metaOnly) return true;
    if ((unsigned long long)W * H > 200000000ull) return false;
    Com<IWICFormatConverter> c;
    if (FAILED(w->CreateFormatConverter(&c)) || FAILED(c->Initialize(fr.p, GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom))) return false;
    IWICBitmapSource* src = c.p;
    Com<IWICBitmapFlipRotator> r;
    int t = o == 3 ? WICBitmapTransformRotate180 : o == 6 ? WICBitmapTransformRotate90 : o == 8 ? WICBitmapTransformRotate270 : o == 2 ? WICBitmapTransformFlipHorizontal : o == 4 ? WICBitmapTransformFlipVertical : 0;
    if (t && SUCCEEDED(w->CreateBitmapFlipRotator(&r)) && SUCCEEDED(r->Initialize(c.p, (WICBitmapTransformOptions)t))) {
        src = r.p;
        src->GetSize(&W, &H);
        out.w = W;
        out.h = H;
    }
    out.px.resize((size_t)W * H);
    return SUCCEEDED(src->CopyPixels(nullptr, W * 4, W * H * 4, (BYTE*)out.px.data()));
}
bool savePng(const std::wstring& f, const Pixels& p) {
    Com<IWICImagingFactory> w;
    Com<IWICStream> s;
    Com<IWICBitmapEncoder> e;
    Com<IWICBitmapFrameEncode> fr;
    WICPixelFormatGUID pf = GUID_WICPixelFormat32bppBGRA;
    return SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_IWICImagingFactory, (void**)&w)) && SUCCEEDED(w->CreateStream(&s)) &&
           SUCCEEDED(s->InitializeFromFilename(f.c_str(), GENERIC_WRITE)) && SUCCEEDED(w->CreateEncoder(GUID_ContainerFormatPng, nullptr, &e)) &&
           SUCCEEDED(e->Initialize(s.p, WICBitmapEncoderNoCache)) && SUCCEEDED(e->CreateNewFrame(&fr, nullptr)) && SUCCEEDED(fr->Initialize(nullptr)) &&
           SUCCEEDED(fr->SetSize(p.w, p.h)) && SUCCEEDED(fr->SetPixelFormat(&pf)) && SUCCEEDED(fr->WritePixels(p.h, p.w * 4, (UINT)p.px.size() * 4, (BYTE*)p.px.data())) &&
           SUCCEEDED(fr->Commit()) && SUCCEEDED(e->Commit());
}
bool encodeJpeg(const Pixels& p, Bytes& out) {
    std::vector<uint8_t> rgb((size_t)p.w * p.h * 3);
    for (size_t i = 0; i < p.px.size(); ++i) { rgb[i * 3] = (uint8_t)p.px[i]; rgb[i * 3 + 1] = (uint8_t)(p.px[i] >> 8); rgb[i * 3 + 2] = (uint8_t)(p.px[i] >> 16); }
    Com<IWICImagingFactory> w;
    Com<IStream> s;
    Com<IWICBitmapEncoder> e;
    Com<IWICBitmapFrameEncode> fr;
    Com<IPropertyBag2> bag;
    WICPixelFormatGUID pf = GUID_WICPixelFormat24bppBGR;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_IWICImagingFactory, (void**)&w)) || FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &s)) ||
        FAILED(w->CreateEncoder(GUID_ContainerFormatJpeg, nullptr, &e)) || FAILED(e->Initialize(s.p, WICBitmapEncoderNoCache)) || FAILED(e->CreateNewFrame(&fr, &bag))) return false;
    PROPBAG2 opt{};
    opt.pstrName = (LPOLESTR)L"ImageQuality";
    VARIANT q;
    VariantInit(&q);
    q.vt = VT_R4;
    q.fltVal = 0.85f;
    if (bag.p) bag->Write(1, &opt, &q);
    if (FAILED(fr->Initialize(bag.p)) || FAILED(fr->SetSize(p.w, p.h)) || FAILED(fr->SetResolution(96, 96)) || FAILED(fr->SetPixelFormat(&pf)) || pf != GUID_WICPixelFormat24bppBGR ||
        FAILED(fr->WritePixels(p.h, p.w * 3, (UINT)rgb.size(), rgb.data())) || FAILED(fr->Commit()) || FAILED(e->Commit())) return false;
    STATSTG st{};
    if (FAILED(s->Stat(&st, STATFLAG_NONAME))) return false;
    out.resize((size_t)st.cbSize.QuadPart);
    LARGE_INTEGER z{};
    ULONG got = 0;
    return !out.empty() && SUCCEEDED(s->Seek(z, STREAM_SEEK_SET, nullptr)) && SUCCEEDED(s->Read(out.data(), (ULONG)out.size(), &got)) && got == out.size();
}
void whiteToAlpha(Pixels& p) {
    for (auto& c : p.px) {
        int m = std::min({(int)(c & 255), (int)(c >> 8 & 255), (int)(c >> 16 & 255)});
        int a = (int)(c >> 24) * std::clamp((235 - m) * 255 / 95, 0, 255) / 255;
        c = (c & 0xFFFFFF) | (uint32_t)a << 24;
    }
}

struct SignState { std::vector<std::vector<Gdiplus::PointF>> st; bool down = false, done = false, ok = false; int H = 0; };
static void signDraw(Gdiplus::Graphics& g, SignState& s, float ox, float oy, float k) {
    using namespace Gdiplus;
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    Pen p(Color(255, 16, 42, 120), 2.6f * k * g_dpi / 96);
    p.SetLineCap(LineCapRound, LineCapRound, DashCapRound);
    p.SetLineJoin(LineJoinRound);
    for (auto v : s.st) {
        for (auto& q : v) { q.X = (q.X - ox) * k; q.Y = (q.Y - oy) * k; }
        if (v.size() == 1) v.push_back({v[0].X + .5f, v[0].Y});
        g.DrawCurve(&p, v.data(), (INT)v.size(), .5f);
    }
}
static LRESULT CALLBACK signProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    auto* s = (SignState*)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (!s) return DefWindowProcW(h, m, w, l);
    switch (m) {
    case WM_LBUTTONDOWN: if (GET_Y_LPARAM(l) < s->H) { SetCapture(h); s->down = true; s->st.push_back({{(float)GET_X_LPARAM(l), (float)GET_Y_LPARAM(l)}}); } return 0;
    case WM_MOUSEMOVE: if (s->down) { s->st.back().push_back({(float)GET_X_LPARAM(l), (float)GET_Y_LPARAM(l)}); InvalidateRect(h, nullptr, FALSE); } return 0;
    case WM_LBUTTONUP: s->down = false; ReleaseCapture(); InvalidateRect(h, nullptr, FALSE); return 0;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        BackBuffer b(h);
        fill(b.dc, b.rc, RGB(243, 245, 248));
        RECT r{0, 0, b.rc.right, s->H};
        fill(b.dc, r, RGB(255, 255, 255));
        RECT ln{S(30), s->H - S(40), b.rc.right - S(30), s->H - S(39)};
        fill(b.dc, ln, RGB(200, 206, 216));
        Gdiplus::Graphics g(b.dc);
        signDraw(g, *s, 0, 0, 1);
        return 0;
    }
    case WM_COMMAND:
        if (LOWORD(w) == 1) { s->ok = !s->st.empty(); s->done = s->ok; }
        else if (LOWORD(w) == 3) { s->st.clear(); InvalidateRect(h, nullptr, FALSE); }
        else if (LOWORD(w) == 2) s->done = true;
        return 0;
    case WM_CLOSE: s->done = true; return 0;
    }
    return DefWindowProcW(h, m, w, l);
}
bool drawSignature(HWND owner, Pixels& out) {
    WNDCLASSW c{};
    c.lpfnWndProc = signProc;
    c.hInstance = g_inst;
    c.lpszClassName = L"MinhPDFSign";
    c.hCursor = LoadCursor(nullptr, IDC_CROSS);
    RegisterClassW(&c);
    SignState s;
    s.H = S(230);
    RECT r{0, 0, S(560), s.H + S(54)}, o;
    AdjustWindowRect(&r, WS_POPUP | WS_CAPTION | WS_SYSMENU, FALSE);
    GetWindowRect(owner, &o);
    int W = r.right - r.left, H = r.bottom - r.top;
    HWND h = CreateWindowExW(WS_EX_DLGMODALFRAME, L"MinhPDFSign", T(L"Vẽ chữ ký bằng chuột hoặc bút", L"Draw your signature"), WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_CLIPCHILDREN,
                             (o.left + o.right - W) / 2, (o.top + o.bottom - H) / 2, W, H, owner, nullptr, g_inst, nullptr);
    SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)&s);
    const wchar_t* names[] = {T(L"Dùng", L"Use"), T(L"Huỷ", L"Cancel"), T(L"Vẽ lại", L"Clear")};
    int xs[] = {S(560) - S(210), S(560) - S(108), S(12)};
    for (int i = 0; i < 3; ++i) {
        HWND b = CreateWindowW(L"BUTTON", names[i], WS_CHILD | WS_VISIBLE, xs[i], s.H + S(12), S(96), S(30), h, (HMENU)(INT_PTR)(i + 1), g_inst, nullptr);
        SendMessageW(b, WM_SETFONT, (WPARAM)fonts[F_UI], 0);
    }
    ShowWindow(h, SW_SHOW);
    EnableWindow(owner, FALSE);
    MSG m;
    while (!s.done && GetMessageW(&m, nullptr, 0, 0) > 0) { TranslateMessage(&m); DispatchMessageW(&m); }
    EnableWindow(owner, TRUE);
    DestroyWindow(h);
    SetForegroundWindow(owner);
    if (!s.ok) return false;
    float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f, k = 3.f * 96 / g_dpi;
    for (auto& v : s.st) for (auto& p : v) { x0 = std::min(x0, p.X); y0 = std::min(y0, p.Y); x1 = std::max(x1, p.X); y1 = std::max(y1, p.Y); }
    float pad = 4.f * g_dpi / 96;
    out.w = (int)((x1 - x0 + 2 * pad) * k);
    out.h = (int)((y1 - y0 + 2 * pad) * k);
    out.px.assign((size_t)out.w * out.h, 0);
    Gdiplus::Bitmap bm(out.w, out.h, out.w * 4, PixelFormat32bppARGB, (BYTE*)out.px.data());
    Gdiplus::Graphics g(&bm);
    signDraw(g, s, x0 - pad, y0 - pad, k);
    g.Flush(Gdiplus::FlushIntentionSync);
    return true;
}

// ---------------------------------------------------------------- hệ thống

void setClipText(const std::wstring& s) {
    if (!OpenClipboard(hMain)) return;
    EmptyClipboard();
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, (s.size() + 1) * 2);
    memcpy(GlobalLock(g), s.c_str(), (s.size() + 1) * 2);
    GlobalUnlock(g);
    SetClipboardData(CF_UNICODETEXT, g);
    CloseClipboard();
}
std::wstring getClipText() {
    std::wstring s;
    if (!OpenClipboard(hMain)) return s;
    if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) {
        if (auto* p = (const wchar_t*)GlobalLock(h)) s = p;
        GlobalUnlock(h);
    }
    CloseClipboard();
    return s;
}
void setClipImage(const Pixels& p) {
    if (!OpenClipboard(hMain)) return;
    EmptyClipboard();
    HGLOBAL g = GlobalAlloc(GMEM_MOVEABLE, sizeof(BITMAPINFOHEADER) + p.px.size() * 4);
    auto* h = (BITMAPINFOHEADER*)GlobalLock(g);
    *h = {sizeof(BITMAPINFOHEADER), p.w, p.h, 1, 32, BI_RGB, (DWORD)p.px.size() * 4, 3780, 3780, 0, 0};
    for (int y = 0; y < p.h; ++y) memcpy((uint32_t*)(h + 1) + (size_t)y * p.w, &p.px[(size_t)(p.h - 1 - y) * p.w], (size_t)p.w * 4);
    GlobalUnlock(g);
    SetClipboardData(CF_DIB, g);
    CloseClipboard();
}
std::wstring dataDir() {
    wchar_t p[MAX_PATH] = L"";
    SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, p);
    std::wstring d = std::wstring(p) + L"\\MinhPDF";
    CreateDirectoryW(d.c_str(), nullptr);
    return d;
}
static const wchar_t* kReg = L"Software\\MinhPDF";
int regInt(const wchar_t* n, int def) {
    DWORD v, z = 4;
    return RegGetValueW(HKEY_CURRENT_USER, kReg, n, RRF_RT_REG_DWORD, nullptr, &v, &z) ? def : (int)v;
}
void regSet(const wchar_t* n, int v) { RegSetKeyValueW(HKEY_CURRENT_USER, kReg, n, REG_DWORD, &v, 4); }
std::wstring regStr(const wchar_t* n) {
    DWORD z = 0;
    if (RegGetValueW(HKEY_CURRENT_USER, kReg, n, RRF_RT_REG_SZ, nullptr, nullptr, &z)) return {};
    std::wstring s(z / 2 + 1, 0);
    z = (DWORD)s.size() * 2;
    RegGetValueW(HKEY_CURRENT_USER, kReg, n, RRF_RT_REG_SZ, nullptr, s.data(), &z);
    return s.c_str();
}
void regSet(const wchar_t* n, const std::wstring& v) { RegSetKeyValueW(HKEY_CURRENT_USER, kReg, n, REG_SZ, v.c_str(), (DWORD)(v.size() + 1) * 2); }
std::wstring pretty(double v, int d) {
    wchar_t b[64];
    swprintf(b, 64, L"%.*f", d, v);
    if (!g_english) for (wchar_t* p = b; *p; ++p) if (*p == L'.') *p = L',';
    return b;
}
