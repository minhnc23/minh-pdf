// Luồng nền: vẽ mảnh trang, ảnh thu nhỏ và quét tìm kiếm / chú thích.
#include "app.h"

static std::thread worker;
static std::mutex qm;
static std::condition_variable qc;
static std::deque<TileReq> tiles, thumbs;
static std::deque<ScanJob> scans;
static bool quit = false;

static void run() {
    int aborted = 0;
    for (;;) {
        TileReq t;
        ScanJob s;
        int what = 0;
        {
            std::unique_lock l(qm);
            qc.wait(l, [] { return quit || !tiles.empty() || !thumbs.empty() || !scans.empty(); });
            if (quit) return;
            if (!tiles.empty()) { t = tiles.front(); tiles.pop_front(); what = 1; }
            else if (!thumbs.empty()) { t = thumbs.front(); thumbs.pop_front(); what = 1; }
            else { s = scans.front(); scans.pop_front(); what = 2; }
        }
        // Nhường giao diện: đợi một nhịp nếu người dùng vừa thao tác làm ngắt việc vẽ.
        while (g_uiWaiting > 0 || (aborted > 2 && GetTickCount64() - g_uiLast < 60)) {
            if (quit) return;
            Sleep(1);
        }
        if (what == 1) {
            auto* d = new TileDone{t, {}};
            bool ok = false;
            {
                std::lock_guard g(g_pdfMutex);
                if (t.doc->closed || t.doc->structure != t.structure) { delete d; continue; }
                d->q.rev = t.doc->pageRev(t.k.page);
                ok = t.doc->render(t.k.page, t.k.pw, t.k.ph, t.k.x, t.k.y, t.w, t.h, t.k.rot, (PageColors)t.k.colors, false, true, d->px);
            }
            if (ok) {
                aborted = 0;
                if (!PostMessageW(hView, WM_APP_TILE, 0, (LPARAM)d)) delete d;
            } else {
                ++aborted;
                delete d;
                std::lock_guard l(qm);
                (t.thumb ? thumbs : tiles).push_front(t);
            }
        } else {
            auto* d = new ScanDone{s.kind, s.token, s.next, s.left <= 1, {}, {}};
            {
                std::lock_guard g(g_pdfMutex);
                if (s.doc->closed || s.doc->structure != s.structure) { delete d; continue; }
                if (s.kind == ScanJob::Search) d->hits = s.doc->search(s.next, s.needle, s.opt);
                else d->annots = s.doc->annots(s.next);
            }
            if (!PostMessageW(hMain, WM_APP_SCAN, 0, (LPARAM)d)) delete d;
            if (--s.left > 0) {
                s.next = (s.next + 1) % std::max(1, s.doc->pageCount());
                std::lock_guard l(qm);
                // Chỉ tiếp tục nếu chưa có lượt quét mới cùng loại thay thế.
                bool replaced = false;
                for (auto& o : scans) replaced = replaced || (o.kind == s.kind && o.doc == s.doc && o.token != s.token);
                if (!replaced && !s.doc->closed) scans.push_front(s);
            }
        }
    }
}

void rendererStart() { worker = std::thread(run); }
void rendererStop() {
    {
        std::lock_guard l(qm);
        quit = true;
        tiles.clear();
        thumbs.clear();
        scans.clear();
    }
    qc.notify_all();
    if (worker.joinable()) worker.join();
}
void rendererWant(std::vector<TileReq> a, std::vector<TileReq> b) {
    std::lock_guard l(qm);
    tiles.assign(a.begin(), a.end());
    thumbs.assign(b.begin(), b.end());
    qc.notify_one();
}
void rendererCancelScan(ScanJob::Kind k, Doc* d) {
    std::lock_guard l(qm);
    std::erase_if(scans, [&](const ScanJob& j) { return j.kind == k && j.doc.get() == d; });
}
void rendererScan(ScanJob j) {
    if (j.left <= 0) return;
    rendererCancelScan(j.kind, j.doc.get());
    std::lock_guard l(qm);
    if (j.kind == ScanJob::Search) scans.push_front(j); else scans.push_back(j);
    qc.notify_one();
}
