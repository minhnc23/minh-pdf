// Nhận dạng chữ trong trang scan: vẽ trang thành ảnh, gửi cho tiến trình ocr.exe, nhận lại vị trí từng từ.
#include "app.h"
#include <algorithm>

struct Job {
    std::shared_ptr<Doc> doc;
    std::vector<int> pages;
    int structure = 0;
    std::atomic<int> next{0}, done{0}, failed{0}, running{0};
    std::atomic<bool> stop{false};
    std::mutex m;
    std::vector<OcrPage> out;
    std::set<Child*> kids;
};
static std::shared_ptr<Job> job;

static std::wstring appDir() {
    wchar_t p[MAX_PATH * 4];
    GetModuleFileNameW(nullptr, p, MAX_PATH * 4);
    std::wstring s = p;
    return s.substr(0, s.find_last_of(L'\\'));
}

// Vẽ theo từng dải để không giữ khoá lâu, giao diện vẫn mượt trong lúc nhận dạng.
static bool shoot(Job& j, int pg, Pixels& p, int& dpi) {
    PtD z;
    {
        std::lock_guard g(g_pdfMutex);
        if (j.doc->closed || j.doc->structure != j.structure) return false;
        z = j.doc->pageSize(pg);
    }
    double k = std::min(300 / 72.0, 4600 / std::max(1.0, std::max(z.x, z.y)));
    dpi = std::max(70, (int)(k * 72 + .5));
    p.w = std::max(1, (int)(z.x * k));
    p.h = std::max(1, (int)(z.y * k));
    p.px.resize((size_t)p.w * p.h);
    for (int y = 0; y < p.h; y += 512) {
        while (g_uiWaiting > 0 && !j.stop) Sleep(1);
        Pixels b;
        int h = std::min(512, p.h - y);
        std::lock_guard g(g_pdfMutex);
        if (j.stop || j.doc->closed || j.doc->structure != j.structure) return false;
        j.doc->render(pg, p.w, p.h, 0, y, p.w, h, 0, PageColors::Normal, false, false, b);
        std::copy(b.px.begin(), b.px.end(), p.px.begin() + (size_t)y * p.w);
    }
    return true;
}
static bool recognize(Child& c, const Pixels& p, int dpi, OcrPage& o) {
    int32_t h[3] = {p.w, p.h, dpi};
    Bytes g(p.px.size());
    for (size_t i = 0; i < g.size(); ++i) { uint32_t v = p.px[i]; g[i] = (uint8_t)(((v & 255) * 29 + (v >> 8 & 255) * 150 + (v >> 16 & 255) * 77) >> 8); }
    if (!c.write(h, sizeof h) || !c.write(g.data(), g.size())) return false;
    const double W = p.w, H = p.h;
    for (std::string s; c.line(s);) {
        if (s == "END") return true;
        int a, b, x, y, u, v;
        if (sscanf(s.c_str(), "L %d %d %d %d %d %d", &a, &b, &x, &y, &u, &v) == 6)
            o.lines.push_back({{a / W, b / H, x / W, y / H}, u / H, v / H, {}});
        else if (size_t t = s.find('\t'); t != std::string::npos && !o.lines.empty() && sscanf(s.c_str(), "W %d %d %d %d %d", &a, &b, &x, &y, &u) == 5 && u >= 25)
            o.lines.back().words.push_back({a / W, x / W, utf8to16(s.substr(t + 1))});
    }
    return false;
}
static void worker(std::shared_ptr<Job> j) {
    auto c = std::make_unique<Child>();
    std::string s;
    std::wstring dir = appDir();
    // Dùng thư mục hiện hành thay cho đường dẫn, vì thư viện nhận dạng không đọc được đường dẫn có dấu.
    bool ok = c->start(L"\"" + dir + L"\\ocr.exe\" . vie", dir);
    { std::lock_guard g(j->m); if (ok) j->kids.insert(c.get()); }
    ok = ok && c->line(s) && s == "READY";
    while (ok && !j->stop) {
        int i = j->next++;
        if (i >= (int)j->pages.size()) break;
        OcrPage o;
        o.page = j->pages[i];
        Pixels p;
        int dpi = 0;
        if (!shoot(*j, o.page, p, dpi)) { j->stop = true; break; }
        cleanScan(p, false);
        if (!recognize(*c, p, dpi, o)) { ++j->failed; break; }
        { std::lock_guard g(j->m); j->out.push_back(std::move(o)); }
        PostMessageW(hMain, WM_APP_OCR, 0, ++j->done);
    }
    { std::lock_guard g(j->m); j->kids.erase(c.get()); }
    c.reset();
    if (!--j->running) PostMessageW(hMain, WM_APP_OCR, 1, 0);
}

bool ocrBusy() { return job != nullptr; }
void ocrStop() {
    if (!job) return;
    job->stop = true;
    std::lock_guard g(job->m);
    for (Child* c : job->kids) c->kill();
}
static void showJob(int done) {
    const int n = (int)job->pages.size();
    statusJob(C_OCR, T(L"Đang nhận dạng chữ: ", L"Recognizing text: ") + std::to_wstring(done) + L"/" + std::to_wstring(n) + T(L" trang", L" pages"), (double)done / n);
}
void ocrStart(std::shared_ptr<Doc> d, std::vector<int> pages) {
    if (job) return;
    if (GetFileAttributesW((appDir() + L"\\ocr.exe").c_str()) == INVALID_FILE_ATTRIBUTES || GetFileAttributesW((appDir() + L"\\vie.traineddata").c_str()) == INVALID_FILE_ATTRIBUTES) {
        message(T(L"Thiếu bộ nhận dạng chữ (ocr.exe, vie.traineddata). Hãy cài lại phần mềm.", L"The text recognition files (ocr.exe, vie.traineddata) are missing. Please reinstall the app."), MB_ICONERROR);
        return;
    }
    // Trang đã có chữ thì bỏ qua để không tạo hai lớp chữ chồng nhau.
    size_t all = pages.size();
    {
        Progress pr(T(L"Đang tìm trang chưa có chữ", L"Checking which pages need recognition"), true);
        int k = 0;
        std::erase_if(pages, [&](int p) {
            if (pr.stopped()) return false;
            pr.step(k++, (int)all);
            std::wstring s = d->pageText(p);
            return std::count_if(s.begin(), s.end(), [](wchar_t c) { return c > 32; }) >= 20;
        });
        if (pr.stopped()) return;
    }
    if (pages.empty()) {
        message(T(L"Các trang này đã có chữ, có thể tìm và sao chép ngay.", L"These pages already contain text you can search and copy."));
        return;
    }
    job = std::make_shared<Job>();
    job->doc = d;
    job->pages = pages;
    job->structure = d->structure;
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    int n = std::clamp((int)si.dwNumberOfProcessors / 2, 1, 4);
    job->running = n = std::min(n, (int)pages.size());
    for (int i = 0; i < n; ++i) std::thread(worker, job).detach();
    status(L"");
    showJob(0);
    if (all > pages.size()) status(T(L"Bỏ qua ", L"Skipping ") + std::to_wstring(all - pages.size()) + T(L" trang đã có chữ.", L" pages that already have text."));
    updateUi();
}
// Trả về tài liệu vừa được thêm lớp chữ, hoặc rỗng.
std::shared_ptr<Doc> ocrMessage(WPARAM w, LPARAM l) {
    if (!job) return nullptr;
    if (!w) {
        if (!job->stop) showJob((int)l);
        return nullptr;
    }
    auto j = std::move(job);
    job = nullptr;
    statusJob(C_OCR, L"", 0);
    updateUi();
    if (j->doc->closed) { status(L""); return nullptr; }
    if (j->doc->structure != j->structure) {
        message(T(L"Các trang đã thay đổi trong lúc nhận dạng nên kết quả không dùng được. Hãy chạy lại.", L"The pages changed during recognition, so the result can't be used. Please run it again."), MB_ICONWARNING);
        return nullptr;
    }
    int words = 0, got = (int)j->out.size(), want = (int)j->pages.size();
    for (auto& p : j->out) for (auto& s : p.lines) words += (int)s.words.size();
    bool put = true;
    if (words) { Progress pr(T(L"Đang ghi lớp chữ", L"Adding the text layer")); put = j->doc->addTextLayer(j->out); }
    if (!put) {
        message(T(L"Không ghi được lớp chữ vào tài liệu.", L"Could not add the text layer to the document."), MB_ICONERROR);
        return nullptr;
    }
    if (got < want && !j->stop) message(T(L"Bộ nhận dạng bị lỗi giữa chừng. Số trang đã xong: ", L"Recognition stopped with an error. Pages finished: ") + std::to_wstring(got) + L"/" + std::to_wstring(want), MB_ICONWARNING);
    status(words ? T(L"Đã nhận dạng ", L"Recognized ") + std::to_wstring(words) + T(L" từ trên ", L" words on ") + std::to_wstring(got) + T(L" trang. Giờ có thể tìm và sao chép chữ; nhớ bấm Lưu.", L" pages. You can now search and copy the text; remember to save.")
                 : got ? T(L"Không tìm thấy chữ nào trong ảnh.", L"No text was found in the images.") : T(L"Đã dừng nhận dạng chữ.", L"Recognition stopped."));
    return words ? j->doc : nullptr;
}
