// Cửa sổ tiến trình chạy trên luồng riêng nên vẫn cập nhật khi luồng chính đang bận ghi file, ghép trang…
#include "app.h"
#include <algorithm>
#include <atomic>
#include <mutex>
#include <thread>

namespace {
struct State {
    std::mutex m;
    std::wstring title, text;
    std::atomic<double> frac{-1};
    std::atomic<bool> stop{false}, shown{false};
    std::atomic<int> paused{0};
    HANDLE done = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    RECT over{};
    bool canStop = false, hot = false, tracking = false;
    double lo = 0, hi = 1;
    ~State() { CloseHandle(done); }
};
State* cur;
DWORD owner;

RECT stopBox(HWND h) {
    RECT r;
    GetClientRect(h, &r);
    return {r.right - S(16) - S(84), r.bottom - S(14) - S(28), r.right - S(16), r.bottom - S(14)};
}
LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
    State* s = (State*)GetWindowLongPtrW(h, GWLP_USERDATA);
    if (!s) return DefWindowProcW(h, m, w, l);
    POINT p{(short)LOWORD(l), (short)HIWORD(l)};
    switch (m) {
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_ERASEBKGND: return 1;
    case WM_CLOSE: return 0;
    case WM_TIMER: {
        if (WaitForSingleObject(s->done, 0) == WAIT_OBJECT_0) { DestroyWindow(h); return 0; }
        // Ẩn khi đang có hộp thoại hỏi người dùng, hoặc khi họ chuyển sang phần mềm khác.
        DWORD pid = 0;
        HWND f = GetForegroundWindow();
        if (f) GetWindowThreadProcessId(f, &pid);
        const bool show = !s->paused && (!f || pid == GetCurrentProcessId());
        if (show != (IsWindowVisible(h) != 0)) ShowWindow(h, show ? SW_SHOWNOACTIVATE : SW_HIDE);
        if (show) { s->shown = true; InvalidateRect(h, nullptr, FALSE); }
        return 0;
    }
    case WM_MOUSEMOVE: {
        RECT r = stopBox(h);
        s->hot = s->canStop && PtInRect(&r, p);
        if (!s->tracking) { TRACKMOUSEEVENT t{sizeof t, TME_LEAVE, h, 0}; s->tracking = TrackMouseEvent(&t); }
        return 0;
    }
    case WM_MOUSELEAVE: s->hot = s->tracking = false; return 0;
    case WM_LBUTTONUP: { RECT r = stopBox(h); if (s->canStop && PtInRect(&r, p)) s->stop = true; return 0; }
    case WM_SETCURSOR: SetCursor(LoadCursor(nullptr, IDC_ARROW)); return 1;
    case WM_PAINT: {
        BackBuffer b(h);
        HDC dc = b.dc;
        std::wstring title, text1;
        { std::lock_guard g(s->m); title = s->title; text1 = s->text; }
        fill(dc, b.rc, th.accent);
        fill(dc, {1, 1, b.rc.right - 1, b.rc.bottom - 1}, th.bar);
        const double f = s->frac;
        const int x = S(16), r = b.rc.right - S(16);
        text(dc, title, {x, S(10), r - S(50), S(34)}, th.text, F_BOLD);
        if (f >= 0) text(dc, std::to_wstring((int)(std::min(f, 1.0) * 100)) + L"%", {r - S(50), S(10), r, S(34)}, th.text, F_UI, DT_RIGHT | DT_VCENTER | DT_SINGLELINE);
        drawBar(dc, {x, S(40), r, S(47)}, f);
        text(dc, s->stop ? T(L"Đang dừng…", L"Stopping…") : text1, {x, S(52), s->canStop ? r - S(92) : r, S(76)}, th.dim, F_SMALL);
        if (s->canStop) {
            RECT q = stopBox(h);
            roundRect(dc, q, S(5), s->hot ? th.hover : th.bar, 255, th.line);
            text(dc, T(L"Dừng", L"Stop"), q, s->stop ? th.dim : th.text, F_UI, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
        return 0;
    }
    case WM_DESTROY: PostQuitMessage(0); return 0;
    }
    return DefWindowProcW(h, m, w, l);
}
void run(State* s) {
    if (WaitForSingleObject(s->done, 350) == WAIT_OBJECT_0) return;  // việc xong nhanh thì khỏi hiện
    WNDCLASSW c{};
    c.lpfnWndProc = proc;
    c.hInstance = g_inst;
    c.lpszClassName = L"MinhPDFProgress";
    RegisterClassW(&c);
    const int W = S(400), H = S(s->canStop ? 104 : 84);
    // Không đặt cửa sổ chính làm chủ: luồng chính đang bận sẽ kéo cửa sổ này đứng theo.
    HWND h = CreateWindowExW(WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, L"MinhPDFProgress", L"", WS_POPUP,
                             (s->over.left + s->over.right - W) / 2, (s->over.top + s->over.bottom - H) / 2, W, H, nullptr, nullptr, g_inst, nullptr);
    if (!h) return;
    SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)s);
    SendMessageW(h, WM_TIMER, 1, 0);
    if (!IsWindow(h)) return;
    SetTimer(h, 1, 50, nullptr);
    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) DispatchMessageW(&m);
}
bool onReport(double f) {
    if (!cur || GetCurrentThreadId() != owner) return false;
    cur->frac = f < 0 ? -1 : cur->lo + (cur->hi - cur->lo) * std::min(f, 1.0);
    return cur->stop;
}
}  // namespace

struct Progress::Impl { State s; std::thread t; };

Progress::Progress(const std::wstring& title, bool canStop) {
    if (cur) return;  // đang nằm trong một quy trình lớn hơn, để quy trình đó báo
    p_ = std::make_unique<Impl>();
    State& s = p_->s;
    s.title = title;
    s.canStop = canStop;
    if (!hMain || !IsWindowVisible(hMain) || IsIconic(hMain) || !GetWindowRect(hMain, &s.over)) SystemParametersInfoW(SPI_GETWORKAREA, 0, &s.over, 0);
    cur = &s;
    owner = GetCurrentThreadId();
    g_report = onReport;
    SetCursor(LoadCursor(nullptr, IDC_WAIT));
    p_->t = std::thread(run, &s);
}
Progress::~Progress() {
    if (!p_) return;
    g_report = nullptr;
    cur = nullptr;
    SetEvent(p_->s.done);
    p_->t.join();
    if (p_->s.shown) {  // bỏ các cú bấm và phím gõ trong lúc chờ, tránh kích hoạt nhầm
        MSG m;
        while (PeekMessageW(&m, nullptr, WM_MOUSEFIRST, WM_MOUSELAST, PM_REMOVE)) {}
        while (PeekMessageW(&m, nullptr, WM_KEYFIRST, WM_KEYLAST, PM_REMOVE)) {}
    }
    SetCursor(LoadCursor(nullptr, IDC_ARROW));
}
void Progress::step(int i, int n, const std::wstring& text) {
    if (!p_) return;
    State& s = p_->s;
    n = std::max(1, n);
    s.lo = (double)i / n;
    s.hi = (double)(i + 1) / n;
    s.frac = s.lo;
    std::lock_guard g(s.m);
    s.text = text;
}
bool Progress::stopped() const { return p_ && p_->s.stop; }

ProgressPause::ProgressPause() { if (cur && GetCurrentThreadId() == owner) { s_ = cur; ++cur->paused; } }
ProgressPause::~ProgressPause() { if (s_) --((State*)s_)->paused; }
