#include "app.h"
#include <commdlg.h>
#include <cmath>
#include <algorithm>

static bool g_cancel;
static LRESULT CALLBACK progProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_COMMAND || m == WM_CLOSE) { g_cancel = true; return 0; }
    return DefWindowProcW(h, m, w, l);
}

void printDoc(std::shared_ptr<Doc> d, int cur, bool fit) {
    if (!(FPDF_GetDocPermissions(d->d) & 4) && message(T(L"Tài liệu này được đặt là không cho in.", L"This document does not allow printing."), MB_ICONWARNING)) return;
    d->killFormFocus();
    PRINTDLGW pd{sizeof pd};
    pd.hwndOwner = hMain;
    pd.Flags = PD_RETURNDC | PD_NOSELECTION | PD_USEDEVMODECOPIESANDCOLLATE;
    pd.nMinPage = 1;
    pd.nMaxPage = (WORD)std::min(d->pageCount(), 65535);
    pd.nFromPage = pd.nToPage = (WORD)std::min(cur + 1, 65535);
    pd.nCopies = 1;
    if (!PrintDlgW(&pd)) {
        if (CommDlgExtendedError()) message(T(L"Không mở được hộp thoại in. Hãy kiểm tra máy in.", L"Could not open the print dialog. Check your printer."), MB_ICONERROR);
        return;
    }
    HDC dc = pd.hDC;
    int a = 0, b = d->pageCount() - 1;
    if (pd.Flags & PD_PAGENUMS) { a = pd.nFromPage - 1; b = pd.nToPage - 1; }

    WNDCLASSW wc{};
    wc.lpfnWndProc = progProc;
    wc.hInstance = g_inst;
    wc.lpszClassName = L"MinhPDFProgress";
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    RegisterClassW(&wc);
    RECT o;
    GetWindowRect(hMain, &o);
    int W = S(340), H = S(140);
    HWND w = CreateWindowExW(WS_EX_DLGMODALFRAME, L"MinhPDFProgress", T(L"Đang in", L"Printing"), WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_VISIBLE,
                             (o.left + o.right - W) / 2, (o.top + o.bottom - H) / 2, W, H, hMain, nullptr, g_inst, nullptr);
    HWND lab = CreateWindowW(L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_CENTER, S(10), S(18), W - S(40), S(22), w, nullptr, g_inst, nullptr);
    HWND btn = CreateWindowW(L"BUTTON", T(L"Huỷ", L"Cancel"), WS_CHILD | WS_VISIBLE, W / 2 - S(48), S(55), S(90), S(28), w, (HMENU)IDCANCEL, g_inst, nullptr);
    SendMessageW(lab, WM_SETFONT, (WPARAM)font(F_UI), 0);
    SendMessageW(btn, WM_SETFONT, (WPARAM)font(F_UI), 0);
    EnableWindow(hMain, FALSE);
    g_cancel = false;
    auto pump = [] { MSG m; while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageW(&m); } };

    DOCINFOW di{sizeof di};
    di.lpszDocName = d->title.c_str();
    bool ok = StartDocW(dc, &di) > 0;
    bool started = ok;
    int dx = GetDeviceCaps(dc, LOGPIXELSX), dy = GetDeviceCaps(dc, LOGPIXELSY);
    int pw = GetDeviceCaps(dc, HORZRES), ph = GetDeviceCaps(dc, VERTRES);
    int ox = GetDeviceCaps(dc, PHYSICALOFFSETX), oy = GetDeviceCaps(dc, PHYSICALOFFSETY);
    int fw = GetDeviceCaps(dc, PHYSICALWIDTH), fh = GetDeviceCaps(dc, PHYSICALHEIGHT);
    SetStretchBltMode(dc, HALFTONE);
    for (int i = a; ok && i <= b && !g_cancel; ++i) {
        SetWindowTextW(lab, (std::wstring(T(L"Trang ", L"Page ")) + std::to_wstring(i + 1) + L" / " + std::to_wstring(b + 1)).c_str());
        pump();
        PtD s = d->pageSize(i);
        int rot = (s.x > s.y) != (pw > ph) && std::fabs(s.x - s.y) > 1 ? 1 : 0;
        double w0 = (rot ? s.y : s.x) / 72 * dx, h0 = (rot ? s.x : s.y) / 72 * dy, k = 1;
        if (fit) k = std::min(pw / w0, ph / h0);
        double dw = w0 * k, dh = h0 * k;
        double x0 = fit ? (pw - dw) / 2 : (fw - dw) / 2 - ox, y0 = fit ? (ph - dh) / 2 : (fh - dh) / 2 - oy;
        // Tối đa 300 dpi, vẽ theo dải để tốn ít bộ nhớ.
        double q = std::min(1.0, 300.0 / std::max(dx, dy));
        int rw = std::max(1, (int)std::lround(dw * q)), rh = std::max(1, (int)std::lround(dh * q));
        ok = StartPage(dc) > 0;
        for (int y = 0; ok && y < rh && !g_cancel; y += 512) {
            int bh = std::min(512, rh - y);
            Pixels px;
            {
                PdfLock l;
                d->render(i, rw, rh, 0, y, rw, bh, rot, PageColors::Normal, true, false, px);
            }
            BITMAPINFO bi{};
            bi.bmiHeader = {sizeof(BITMAPINFOHEADER), rw, -bh, 1, 32, BI_RGB, 0, 0, 0, 0, 0};
            int ya = (int)std::lround(y0 + dh * y / rh), yb = (int)std::lround(y0 + dh * (y + bh) / rh);
            ok = StretchDIBits(dc, (int)std::lround(x0), ya, (int)std::lround(dw), yb - ya, 0, 0, rw, bh, px.px.data(), &bi, DIB_RGB_COLORS, SRCCOPY) != (int)GDI_ERROR;
            pump();
        }
        if (ok) ok = EndPage(dc) > 0;
    }
    if (started) { if (ok && !g_cancel) EndDoc(dc); else AbortDoc(dc); }
    DeleteDC(dc);
    if (pd.hDevMode) GlobalFree(pd.hDevMode);
    if (pd.hDevNames) GlobalFree(pd.hDevNames);
    EnableWindow(hMain, TRUE);
    DestroyWindow(w);
    SetForegroundWindow(hMain);
    if (!ok && !g_cancel) message(T(L"In không thành công. Hãy kiểm tra máy in.", L"Printing failed. Check your printer."), MB_ICONERROR);
}
