#include "app.h"
#include <commdlg.h>
#include <cmath>
#include <algorithm>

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

    DOCINFOW di{sizeof di};
    di.lpszDocName = d->title.c_str();
    bool ok = StartDocW(dc, &di) > 0;
    bool started = ok;
    auto pr = std::make_unique<Progress>(T(L"Đang in", L"Printing"), true);
    int dx = GetDeviceCaps(dc, LOGPIXELSX), dy = GetDeviceCaps(dc, LOGPIXELSY);
    int pw = GetDeviceCaps(dc, HORZRES), ph = GetDeviceCaps(dc, VERTRES);
    int ox = GetDeviceCaps(dc, PHYSICALOFFSETX), oy = GetDeviceCaps(dc, PHYSICALOFFSETY);
    int fw = GetDeviceCaps(dc, PHYSICALWIDTH), fh = GetDeviceCaps(dc, PHYSICALHEIGHT);
    SetStretchBltMode(dc, HALFTONE);
    for (int i = a; ok && i <= b && !pr->stopped(); ++i) {
        pr->step(i - a, b - a + 1, std::wstring(T(L"Trang ", L"Page ")) + std::to_wstring(i - a + 1) + L"/" + std::to_wstring(b - a + 1));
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
        for (int y = 0; ok && y < rh && !pr->stopped(); y += 512) {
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
            report((double)(y + bh) / rh);
        }
        if (ok) ok = EndPage(dc) > 0;
    }
    const bool cancel = pr->stopped();
    if (started) { if (ok && !cancel) EndDoc(dc); else AbortDoc(dc); }
    pr.reset();
    DeleteDC(dc);
    if (pd.hDevMode) GlobalFree(pd.hDevMode);
    if (pd.hDevNames) GlobalFree(pd.hDevNames);
    if (!ok && !cancel) message(T(L"In không thành công. Hãy kiểm tra máy in.", L"Printing failed. Check your printer."), MB_ICONERROR);
}
