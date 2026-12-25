#include "doc.h"
#include <algorithm>
#include <cmath>
#include <cwctype>
#include <set>

std::recursive_mutex g_pdfMutex;
std::atomic<int> g_uiWaiting{0};
std::atomic<ULONGLONG> g_uiLast{0};

static const size_t kUndoMaxDoc = 64u << 20, kUndoMaxTotal = 192u << 20;

std::wstring utf8to16(const std::string& s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}
std::string utf16to8(const std::wstring& s) {
    int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr);
    std::string r(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), r.data(), n, nullptr, nullptr);
    return r;
}
static FPDF_WIDESTRING W(const std::wstring& s) { return reinterpret_cast<FPDF_WIDESTRING>(s.c_str()); }

// Gọi hàm PDFium kiểu "trả về số byte UTF-16 kể cả ký tự kết thúc".
template <class F> static std::wstring readWide(F f) {
    unsigned long n = f(nullptr, 0);
    if (n < 4) return {};
    std::wstring s(n / 2, 0);
    f(reinterpret_cast<FPDF_WCHAR*>(s.data()), n);
    while (!s.empty() && !s.back()) s.pop_back();
    return s;
}

Affine Affine::inverse() const {
    double det = a * d - b * c;
    if (std::fabs(det) < 1e-12) return {};
    Affine r{d / det, -b / det, -c / det, a / det, 0, 0};
    r.e = -(r.a * e + r.c * f);
    r.f = -(r.b * e + r.d * f);
    return r;
}

bool parsePageRange(const std::wstring& s, int count, std::vector<int>& out) {
    out.clear();
    size_t i = 0;
    auto skip = [&] { while (i < s.size() && iswspace(s[i])) ++i; };
    auto num = [&](int& v) {
        skip();
        if (i >= s.size() || !iswdigit(s[i])) return false;
        long long n = 0;
        while (i < s.size() && iswdigit(s[i])) n = std::min(n * 10 + (s[i++] - L'0'), 1000000000LL);
        v = (int)n;
        skip();
        return true;
    };
    for (;;) {
        int a, b;
        if (!num(a)) return false;
        b = a;
        if (i < s.size() && s[i] == L'-') {
            ++i;
            if (!num(b)) return false;
        }
        if (a < 1 || b < 1 || a > count || b > count) return false;
        for (int k = a;; k += a <= b ? 1 : -1) {
            out.push_back(k - 1);
            if (k == b) break;
        }
        if (i >= s.size()) return true;
        if (s[i] != L',' && s[i] != L';') return false;
        ++i;
    }
}

void applyPageColors(uint32_t* p, size_t n, PageColors pc) {
    if (pc == PageColors::Normal) return;
    uint8_t lut[3][256];
    for (int i = 0; i < 256; ++i) {
        if (pc == PageColors::Night) {
            uint8_t v = (uint8_t)(30 + (255 - i) * 200 / 255);
            lut[0][i] = lut[1][i] = lut[2][i] = v;
        } else {
            lut[0][i] = (uint8_t)(40 + i * (0xD8 - 40) / 255);
            lut[1][i] = (uint8_t)(48 + i * (0xEC - 48) / 255);
            lut[2][i] = (uint8_t)(60 + i * (0xF6 - 60) / 255);
        }
    }
    for (size_t i = 0; i < n; ++i) {
        uint32_t c = p[i];
        p[i] = lut[0][c & 255] | lut[1][c >> 8 & 255] << 8 | lut[2][c >> 16 & 255] << 16 | 0xFF000000u;
    }
}

void pdfInit() {
    FPDF_LIBRARY_CONFIG c{};
    c.version = 2;
    FPDF_InitLibraryWithConfig(&c);
}

// ---------------------------------------------------------------- mở / đóng

int Doc::readBlock(void* p, unsigned long pos, unsigned char* buf, unsigned long size) {
    OVERLAPPED o{};
    o.Offset = pos;
    DWORD got = 0;
    return ReadFile((HANDLE)p, buf, size, &got, &o) && got == size;
}

Doc::~Doc() {
    PdfLock l;
    closeDoc();
}

void Doc::closePages() {
    for (auto& [i, h] : pages_) {
        if (h.t) FPDFText_ClosePage(h.t);
        if (h.p) {
            if (form) FORM_OnBeforeClosePage(h.p, form);
            FPDF_ClosePage(h.p);
        }
    }
    pages_.clear();
    affine_.clear();
}
void Doc::exitForm() {
    closePages();
    if (form) FPDFDOC_ExitFormFillEnvironment(form);
    form = nullptr;
    focusPage = -1;
}
void Doc::closeDoc() {
    exitForm();
    if (d) FPDF_CloseDocument(d);
    d = nullptr;
    if (file_ != INVALID_HANDLE_VALUE) CloseHandle(file_);
    file_ = INVALID_HANDLE_VALUE;
    mem_.reset();
}

void Doc::initForm() {
    fi_ = FormInfo{};
    fi_.self = this;
    fi_.version = 1;
    fi_.FFI_Invalidate = [](FPDF_FORMFILLINFO* p, FPDF_PAGE pg, double, double, double, double) {
        Doc* s = static_cast<FormInfo*>(p)->self;
        int i = s->indexOf(pg);
        if (i < 0) return;
        ++s->revs_[i];
        if (s->onInvalidate) s->onInvalidate(i);
    };
    fi_.FFI_SetCursor = [](FPDF_FORMFILLINFO* p, int c) {
        Doc* s = static_cast<FormInfo*>(p)->self;
        if (s->onCursor) s->onCursor(c);
    };
    fi_.FFI_SetTimer = [](FPDF_FORMFILLINFO* p, int ms, TimerCallback cb) {
        Doc* s = static_cast<FormInfo*>(p)->self;
        return s->onSetTimer ? s->onSetTimer(ms, cb) : 0;
    };
    fi_.FFI_KillTimer = [](FPDF_FORMFILLINFO* p, int id) {
        Doc* s = static_cast<FormInfo*>(p)->self;
        if (s->onKillTimer) s->onKillTimer(id);
    };
    fi_.FFI_GetLocalTime = [](FPDF_FORMFILLINFO*) {
        SYSTEMTIME t;
        GetLocalTime(&t);
        return FPDF_SYSTEMTIME{t.wYear, t.wMonth, t.wDayOfWeek, t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds};
    };
    fi_.FFI_OnChange = [](FPDF_FORMFILLINFO* p) {
        Doc* s = static_cast<FormInfo*>(p)->self;
        s->touch(s->focusPage);
    };
    fi_.FFI_GetPage = [](FPDF_FORMFILLINFO* p, FPDF_DOCUMENT, int i) { return static_cast<FormInfo*>(p)->self->page(i); };
    fi_.FFI_GetCurrentPage = [](FPDF_FORMFILLINFO* p, FPDF_DOCUMENT) {
        Doc* s = static_cast<FormInfo*>(p)->self;
        return s->page(std::max(0, s->focusPage));
    };
    fi_.FFI_GetRotation = [](FPDF_FORMFILLINFO*, FPDF_PAGE) { return 0; };
    fi_.FFI_ExecuteNamedAction = [](FPDF_FORMFILLINFO*, FPDF_BYTESTRING) {};
    fi_.FFI_SetTextFieldFocus = [](FPDF_FORMFILLINFO*, FPDF_WIDESTRING, FPDF_DWORD, FPDF_BOOL) {};
    fi_.FFI_DoURIAction = [](FPDF_FORMFILLINFO* p, FPDF_BYTESTRING u) {
        Doc* s = static_cast<FormInfo*>(p)->self;
        if (s->onUri && u) s->onUri(u);
    };
    fi_.FFI_DoGoToAction = [](FPDF_FORMFILLINFO* p, int pg, int, float*, int) {
        Doc* s = static_cast<FormInfo*>(p)->self;
        if (s->onGotoPage) s->onGotoPage(pg);
    };
    form = FPDFDOC_InitFormFillEnvironment(d, &fi_);
    if (form) {
        FPDF_SetFormFieldHighlightColor(form, FPDF_FORMFIELD_UNKNOWN, 0xBFD9FF);
        FPDF_SetFormFieldHighlightAlpha(form, 90);
    }
}

void Doc::loadSizes() {
    int n = FPDF_GetPageCount(d);
    sizes_.resize(n);
    revs_.resize(n, 0);
    for (int i = 0; i < n; ++i) {
        FS_SIZEF s{612, 792};
        FPDF_GetPageSizeByIndexF(d, i, &s);
        if (!(s.width > 0.5f && s.height > 0.5f)) s = {612, 792};
        sizes_[i] = {s.width, s.height};
    }
}

OpenResult Doc::open(const std::wstring& f, const std::string& pw) {
    PdfLock l;
    file_ = CreateFileW(f.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                        OPEN_EXISTING, FILE_FLAG_RANDOM_ACCESS, nullptr);
    if (file_ == INVALID_HANDLE_VALUE) return OpenResult::Failed;
    LARGE_INTEGER sz{};
    GetFileSizeEx(file_, &sz);
    if (sz.QuadPart <= 0 || sz.QuadPart > 0x7FFFFFFF) {
        CloseHandle(file_);
        file_ = INVALID_HANDLE_VALUE;
        return OpenResult::Failed;
    }
    fileSize_ = (size_t)sz.QuadPart;
    access_ = {(unsigned long)sz.QuadPart, &Doc::readBlock, file_};
    d = FPDF_LoadCustomDocument(&access_, pw.empty() ? nullptr : pw.c_str());
    if (!d) {
        bool p = FPDF_GetLastError() == FPDF_ERR_PASSWORD;
        CloseHandle(file_);
        file_ = INVALID_HANDLE_VALUE;
        return p ? OpenResult::Password : OpenResult::Failed;
    }
    password_ = pw;
    path = f;
    title = f.substr(f.find_last_of(L"\\/") + 1);
    loadSizes();
    initForm();
    return OpenResult::Ok;
}

OpenResult Doc::openBytes(Bytes data, const std::string& pw) {
    PdfLock l;
    auto m = std::make_shared<Bytes>(std::move(data));
    d = FPDF_LoadMemDocument64(m->data(), m->size(), pw.empty() ? nullptr : pw.c_str());
    if (!d) return FPDF_GetLastError() == FPDF_ERR_PASSWORD ? OpenResult::Password : OpenResult::Failed;
    mem_ = m;
    fileSize_ = m->size();
    password_ = pw;
    loadSizes();
    initForm();
    return OpenResult::Ok;
}

bool Doc::createEmpty() {
    PdfLock l;
    d = FPDF_CreateNewDocument();
    if (!d) return false;
    initForm();
    return true;
}

int Doc::indexOf(FPDF_PAGE p) const {
    for (auto& [i, h] : pages_) if (h.p == p) return i;
    return -1;
}
int Doc::pageRev(int i) const { return i >= 0 && i < (int)revs_.size() ? revs_[i] : 0; }

void Doc::trim(int keep) {
    while (pages_.size() > 24) {
        auto best = pages_.end();
        for (auto it = pages_.begin(); it != pages_.end(); ++it)
            if (it->first != keep && it->first != focusPage && (best == pages_.end() || it->second.use < best->second.use)) best = it;
        if (best == pages_.end()) return;
        if (best->second.t) FPDFText_ClosePage(best->second.t);
        if (form) FORM_OnBeforeClosePage(best->second.p, form);
        FPDF_ClosePage(best->second.p);
        pages_.erase(best);
    }
}
FPDF_PAGE Doc::page(int i) {
    if (!d || i < 0 || i >= pageCount()) return nullptr;
    auto it = pages_.find(i);
    if (it == pages_.end()) {
        FPDF_PAGE p = FPDF_LoadPage(d, i);
        if (!p) return nullptr;
        it = pages_.emplace(i, PageH{p, nullptr, 0}).first;
        if (form) FORM_OnAfterLoadPage(p, form);
        it->second.use = ++tick_;
        trim(i);
    }
    it->second.use = ++tick_;
    return it->second.p;
}
FPDF_TEXTPAGE Doc::text(int i) {
    FPDF_PAGE p = page(i);
    if (!p) return nullptr;
    PageH& h = pages_[i];
    if (!h.t) h.t = FPDFText_LoadPage(p);
    return h.t;
}

const Affine& Doc::unitToPage(int i, int rot) {
    int key = i * 4 + (rot & 3);
    auto it = affine_.find(key);
    if (it != affine_.end()) return it->second;
    PdfLock l;
    Affine m;
    if (FPDF_PAGE p = page(i)) {
        const int N = 1 << 20;
        double ox, oy, ax, ay, bx, by;
        FPDF_DeviceToPage(p, 0, 0, N, N, rot & 3, 0, 0, &ox, &oy);
        FPDF_DeviceToPage(p, 0, 0, N, N, rot & 3, N, 0, &ax, &ay);
        FPDF_DeviceToPage(p, 0, 0, N, N, rot & 3, 0, N, &bx, &by);
        m = {ax - ox, ay - oy, bx - ox, by - oy, ox, oy};
    }
    return affine_[key] = m;
}

void Doc::touch(int pg) {
    rev_ = nextRev_++;
    if (pg >= 0 && pg < (int)revs_.size()) ++revs_[pg];
    if (onInvalidate) onInvalidate(pg);
}
void Doc::structureChanged() {
    closePages();
    loadSizes();
    ++structure;
    rev_ = nextRev_++;
    if (onInvalidate) onInvalidate(-1);
}

// ---------------------------------------------------------------- lưu / hoàn tác

bool (*g_report)(double);
struct Writer : FPDF_FILEWRITE {
    HANDLE h = INVALID_HANDLE_VALUE;
    Bytes* out = nullptr;
    size_t limit = SIZE_MAX;
    size_t done = 0, expect = 0;  // expect: cỡ file ước chừng để báo tiến độ, 0: không báo
    bool ok = true;
};
static int writeBlock(FPDF_FILEWRITE* p, const void* data, unsigned long n) {
    auto* w = static_cast<Writer*>(p);
    if (w->out) {
        if (w->out->size() + n > w->limit) return w->ok = false;
        auto* b = static_cast<const uint8_t*>(data);
        w->out->insert(w->out->end(), b, b + n);
        return 1;
    }
    DWORD put = 0;
    if (!WriteFile(w->h, data, n, &put, nullptr) || put != n) return w->ok = false;
    w->done += n;
    if (w->expect) report(std::min(.9, .9 * w->done / w->expect));
    return 1;
}
bool Doc::saveBytes(Bytes& out, DWORD flags) {
    PdfLock l;
    Writer w;
    w.version = 1;
    w.WriteBlock = writeBlock;
    w.out = &out;
    return d && FPDF_SaveAsCopy(d, &w, flags) && w.ok;
}

static std::wstring winError(DWORD e) {
    wchar_t* m = nullptr;
    FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr, e, 0, (LPWSTR)&m, 0, nullptr);
    std::wstring s = m ? m : L"";
    if (m) LocalFree(m);
    return s;
}

void Doc::killFormFocus() {
    PdfLock l;
    if (form) FORM_ForceToKillFocus(form);
    focusPage = -1;
}

bool Doc::saveTo(const std::wstring& f, bool removeSecurity, std::wstring* err) {
    PdfLock l;
    killFormFocus();
    std::wstring tmp = f + L".~tmp";
    Writer w;
    w.version = 1;
    w.WriteBlock = writeBlock;
    w.expect = path.empty() ? 0 : fileSize_;
    w.h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (w.h == INVALID_HANDLE_VALUE) {
        if (err) *err = winError(GetLastError());
        return false;
    }
    // Tài liệu đã ký số phải lưu nối tiếp để chữ ký cũ không bị hỏng.
    DWORD flags = removeSecurity ? FPDF_REMOVE_SECURITY
                  : FPDF_GetSignatureCount(d) > 0 && !path.empty() ? FPDF_INCREMENTAL
                                                                  : FPDF_NO_INCREMENTAL;
    bool ok = FPDF_SaveAsCopy(d, &w, flags) && w.ok;
    DWORD e = GetLastError();
    if (ok && !FlushFileBuffers(w.h)) { ok = false; e = GetLastError(); }
    CloseHandle(w.h);
    if (!ok) {
        DeleteFileW(tmp.c_str());
        if (err) *err = winError(e);
        return false;
    }
    // Kiểm tra bản vừa ghi mở lại được trước khi thay file gốc.
    std::string pw = removeSecurity ? std::string() : password_;
    Doc check;
    if (check.open(tmp, pw) != OpenResult::Ok || check.pageCount() != pageCount()) {
        {
            PdfLock l2;
            check.closeDoc();
        }
        DeleteFileW(tmp.c_str());
        if (err) *err = L"Bản lưu không hợp lệ, file gốc được giữ nguyên.";
        return false;
    }
    check.closeDoc();

    closeDoc();
    bool moved = MoveFileExW(tmp.c_str(), f.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    e = GetLastError();
    if (!moved) {
        // Không thay được (file đang bị khoá): giữ nội dung đã sửa trong bộ nhớ.
        HANDLE h = CreateFileW(tmp.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        LARGE_INTEGER sz{};
        Bytes b;
        DWORD got = 0;
        bool read = h != INVALID_HANDLE_VALUE && GetFileSizeEx(h, &sz);
        if (read) {
            b.resize((size_t)sz.QuadPart);
            read = ReadFile(h, b.data(), (DWORD)b.size(), &got, nullptr) && got == b.size();
        }
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
        if (read && openBytes(std::move(b), pw) == OpenResult::Ok) DeleteFileW(tmp.c_str());
        if (err) *err = winError(e);
        if (onInvalidate) onInvalidate(-1);
        return false;
    }
    if (open(f, pw) != OpenResult::Ok) {
        if (err) *err = winError(GetLastError());
        return false;
    }
    savedRev_ = rev_;
    if (onInvalidate) onInvalidate(-1);
    return true;
}

void Doc::pushUndo() {
    PdfLock l;
    redo_.clear();
    if (!undo_.empty() && undo_.back().rev == rev_) return;
    if (fileSize_ > kUndoMaxDoc) { undo_.clear(); return; }
    auto b = std::make_shared<Bytes>();
    Writer w;
    w.version = 1;
    w.WriteBlock = writeBlock;
    w.out = b.get();
    w.limit = kUndoMaxDoc * 2;
    if (!FPDF_SaveAsCopy(d, &w, FPDF_NO_INCREMENTAL) || !w.ok) { undo_.clear(); return; }
    undo_.push_back({b, rev_, structure});
    size_t total = 0;
    for (auto& s : undo_) total += s.data->size();
    while (undo_.size() > 1 && (undo_.size() > 30 || total > kUndoMaxTotal)) {
        total -= undo_.front().data->size();
        undo_.erase(undo_.begin());
    }
}
bool Doc::canUndo() const {
    for (auto& s : undo_) if (s.rev != rev_) return true;
    return false;
}
bool Doc::restore(Snapshot s) {
    Doc probe;  // thử mở trước để không mất tài liệu hiện tại nếu lỗi
    if (probe.openBytes(*s.data, password_) != OpenResult::Ok) return false;
    probe.closeDoc();
    int old = structure;
    closeDoc();
    openBytes(*s.data, password_);
    rev_ = s.rev;
    for (int& r : revs_) ++r;
    if (s.structure != old) ++structure;
    if (onInvalidate) onInvalidate(-1);
    return true;
}
bool Doc::undo() {
    PdfLock l;
    killFormFocus();
    while (!undo_.empty() && undo_.back().rev == rev_) undo_.pop_back();
    if (undo_.empty()) return false;
    auto b = std::make_shared<Bytes>();
    if (!saveBytes(*b, FPDF_NO_INCREMENTAL)) return false;
    Snapshot cur{b, rev_, structure};
    if (!restore(undo_.back())) return false;
    undo_.pop_back();
    redo_.push_back(cur);
    return true;
}
bool Doc::redo() {
    PdfLock l;
    if (redo_.empty()) return false;
    auto b = std::make_shared<Bytes>();
    if (!saveBytes(*b, FPDF_NO_INCREMENTAL)) return false;
    Snapshot cur{b, rev_, structure};
    if (!restore(redo_.back())) return false;
    redo_.pop_back();
    undo_.push_back(cur);
    return true;
}

// ---------------------------------------------------------------- chú thích

static std::wstring fmt(const wchar_t* f, ...) {
    wchar_t b[256];
    va_list a;
    va_start(a, f);
    _vsnwprintf(b, 255, f, a);
    va_end(a);
    b[255] = 0;
    return b;
}
static std::wstring pdfDate() {
    SYSTEMTIME t;
    GetSystemTime(&t);
    return fmt(L"D:%04d%02d%02d%02d%02d%02dZ", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
}
static std::wstring userName() {
    wchar_t b[256];
    DWORD n = 256;
    return GetUserNameW(b, &n) ? b : L"";
}
static std::wstring rgb(COLORREF c, const wchar_t* op) {
    return fmt(L"%.3f %.3f %.3f %ls\n", GetRValue(c) / 255., GetGValue(c) / 255., GetBValue(c) / 255., op);
}
static const char* kKind = "MPKind";

int Doc::finishAnnot(int pg, FPDF_ANNOTATION a, const std::wstring& txt, const char* kind, COLORREF c) {
    if (c != CLR_INVALID) FPDFAnnot_SetStringValue(a, "MPColor", W(fmt(L"%u", (unsigned)c)));
    FPDFAnnot_SetFlags(a, FPDF_ANNOT_FLAG_PRINT);
    if (!txt.empty()) FPDFAnnot_SetStringValue(a, "Contents", W(txt));
    FPDFAnnot_SetStringValue(a, "T", W(userName()));
    FPDFAnnot_SetStringValue(a, "M", W(pdfDate()));
    FPDFAnnot_SetStringValue(a, kKind, W(utf8to16(kind)));
    int idx = FPDFPage_GetAnnotIndex(page(pg), a);
    FPDFPage_CloseAnnot(a);
    touch(pg);
    return idx;
}

int Doc::addMark(int pg, Mark m, const std::vector<RcD>& rects, COLORREF c, const std::wstring& txt) {
    if (rects.empty()) return -1;
    PdfLock l;
    pushUndo();
    FPDF_PAGE p = page(pg);
    if (!p) return -1;
    static const int sub[] = {FPDF_ANNOT_HIGHLIGHT, FPDF_ANNOT_UNDERLINE, FPDF_ANNOT_STRIKEOUT, FPDF_ANNOT_SQUIGGLY};
    static const char* names[] = {"highlight", "underline", "strike", "squiggly"};
    FPDF_ANNOTATION a = FPDFPage_CreateAnnot(p, sub[(int)m]);
    if (!a) return -1;
    FPDFAnnot_SetColor(a, FPDFANNOT_COLORTYPE_Color, GetRValue(c), GetGValue(c), GetBValue(c), 255);
    RcD u = rects[0];
    for (auto& r : rects) {
        FS_QUADPOINTSF q{(float)r.l, (float)r.t, (float)r.r, (float)r.t, (float)r.l, (float)r.b, (float)r.r, (float)r.b};
        FPDFAnnot_AppendAttachmentPoints(a, &q);
        u = {std::min(u.l, r.l), std::max(u.t, r.t), std::max(u.r, r.r), std::min(u.b, r.b)};
    }
    FS_RECTF fr{(float)u.l - 1, (float)u.t + 1, (float)u.r + 1, (float)u.b - 1};
    FPDFAnnot_SetRect(a, &fr);
    if (m == Mark::Underline || m == Mark::Strike) {
        std::wstring s = rgb(c, L"rg");
        for (auto& r : rects) {
            double h = r.t - r.b, y = m == Mark::Underline ? r.b + h * .06 : r.b + h * .42;
            s += fmt(L"%.2f %.2f %.2f %.2f re f\n", r.l, y, r.r - r.l, std::max(.7, h * .06));
        }
        FPDFAnnot_SetAP(a, FPDF_ANNOT_APPEARANCEMODE_NORMAL, W(s));
    }
    return finishAnnot(pg, a, txt, names[(int)m], c);
}

int Doc::addNote(int pg, PtD at, const std::wstring& txt, COLORREF c, int) {
    PdfLock l;
    pushUndo();
    FPDF_PAGE p = page(pg);
    FPDF_ANNOTATION a = p ? FPDFPage_CreateAnnot(p, FPDF_ANNOT_TEXT) : nullptr;
    if (!a) return -1;
    FPDFAnnot_SetColor(a, FPDFANNOT_COLORTYPE_Color, GetRValue(c), GetGValue(c), GetBValue(c), 255);
    double x = at.x, y = at.y - 20;
    FS_RECTF r{(float)x, (float)y + 20, (float)x + 20, (float)y};
    FPDFAnnot_SetRect(a, &r);
    std::wstring s = rgb(c, L"rg") + L"0.25 0.25 0.25 RG 0.9 w 1 j\n" +
        fmt(L"%.2f %.2f m %.2f %.2f l %.2f %.2f l %.2f %.2f l %.2f %.2f l %.2f %.2f l %.2f %.2f l b\n", x + 1.5, y + 18.5, x + 18.5, y + 18.5,
            x + 18.5, y + 5.5, x + 9, y + 5.5, x + 5, y + 1.5, x + 5, y + 5.5, x + 1.5, y + 5.5);
    for (int i = 0; i < 3; ++i) s += fmt(L"%.2f %.2f m %.2f %.2f l S\n", x + 4.5, y + 15 - i * 3., x + (i == 2 ? 11. : 15.5), y + 15 - i * 3.);
    FPDFAnnot_SetAP(a, FPDF_ANNOT_APPEARANCEMODE_NORMAL, W(s));
    return finishAnnot(pg, a, txt, "note", c);
}

int Doc::addShape(int pg, Shape sh, const std::vector<std::vector<PtD>>& st, COLORREF c, double w) {
    if (st.empty() || st[0].size() < 2) return -1;
    PdfLock l;
    pushUndo();
    FPDF_PAGE p = page(pg);
    static const int sub[] = {FPDF_ANNOT_SQUARE, FPDF_ANNOT_CIRCLE, FPDF_ANNOT_STAMP, FPDF_ANNOT_STAMP, FPDF_ANNOT_INK};
    static const char* names[] = {"rect", "ellipse", "line", "arrow", "ink"};
    FPDF_ANNOTATION a = p ? FPDFPage_CreateAnnot(p, sub[(int)sh]) : nullptr;
    if (!a) return -1;
    RcD u{1e9, -1e9, -1e9, 1e9};
    for (auto& s : st) for (auto& q : s) u = {std::min(u.l, q.x), std::max(u.t, q.y), std::max(u.r, q.x), std::min(u.b, q.y)};
    double pad = sh == Shape::Arrow ? w * 4 + 6 : w / 2 + 1;
    FS_RECTF r{(float)(u.l - pad), (float)(u.t + pad), (float)(u.r + pad), (float)(u.b - pad)};
    FPDFAnnot_SetRect(a, &r);
    if (sh == Shape::Line || sh == Shape::Arrow) {
        PtD s = st[0].front(), e = st[0].back();
        double len = std::hypot(e.x - s.x, e.y - s.y), ux = len > 0 ? (e.x - s.x) / len : 1, uy = len > 0 ? (e.y - s.y) / len : 0;
        double head = std::min(w * 4 + 5, std::max(len, 1.0));
        PtD tip = e;
        if (sh == Shape::Arrow) e = {e.x - ux * head * .7, e.y - uy * head * .7};
        FPDF_PAGEOBJECT o = FPDFPageObj_CreateNewPath((float)s.x, (float)s.y);
        FPDFPath_LineTo(o, (float)e.x, (float)e.y);
        FPDFPageObj_SetStrokeColor(o, GetRValue(c), GetGValue(c), GetBValue(c), 255);
        FPDFPageObj_SetStrokeWidth(o, (float)w);
        FPDFPageObj_SetLineCap(o, sh == Shape::Arrow ? FPDF_LINECAP_BUTT : FPDF_LINECAP_ROUND);
        FPDFPath_SetDrawMode(o, FPDF_FILLMODE_NONE, TRUE);
        FPDFAnnot_AppendObject(a, o);
        if (sh == Shape::Arrow) {
            double hx = tip.x - ux * head, hy = tip.y - uy * head, k = head * .42;
            o = FPDFPageObj_CreateNewPath((float)tip.x, (float)tip.y);
            FPDFPath_LineTo(o, (float)(hx - uy * k), (float)(hy + ux * k));
            FPDFPath_LineTo(o, (float)(hx + uy * k), (float)(hy - ux * k));
            FPDFPath_Close(o);
            FPDFPageObj_SetFillColor(o, GetRValue(c), GetGValue(c), GetBValue(c), 255);
            FPDFPath_SetDrawMode(o, FPDF_FILLMODE_WINDING, FALSE);
            FPDFAnnot_AppendObject(a, o);
        }
    } else {
        FPDFAnnot_SetColor(a, FPDFANNOT_COLORTYPE_Color, GetRValue(c), GetGValue(c), GetBValue(c), 255);
        FPDFAnnot_SetBorder(a, 0, 0, (float)w);
        std::wstring s = rgb(c, L"RG") + fmt(L"%.2f w 1 J 1 j\n", w);
        if (sh == Shape::Rect) s += fmt(L"%.2f %.2f %.2f %.2f re S\n", u.l, u.b, u.r - u.l, u.t - u.b);
        else if (sh == Shape::Ellipse) {
            double cx = (u.l + u.r) / 2, cy = (u.t + u.b) / 2, rx = (u.r - u.l) / 2, ry = (u.t - u.b) / 2, k = .5523;
            s += fmt(L"%.2f %.2f m\n", cx + rx, cy);
            s += fmt(L"%.2f %.2f %.2f %.2f %.2f %.2f c\n", cx + rx, cy + k * ry, cx + k * rx, cy + ry, cx, cy + ry);
            s += fmt(L"%.2f %.2f %.2f %.2f %.2f %.2f c\n", cx - k * rx, cy + ry, cx - rx, cy + k * ry, cx - rx, cy);
            s += fmt(L"%.2f %.2f %.2f %.2f %.2f %.2f c\n", cx - rx, cy - k * ry, cx - k * rx, cy - ry, cx, cy - ry);
            s += fmt(L"%.2f %.2f %.2f %.2f %.2f %.2f c s\n", cx + k * rx, cy - ry, cx + rx, cy - k * ry, cx + rx, cy);
        } else {
            for (auto& k : st) {
                std::vector<FS_POINTF> f;
                for (auto& q : k) f.push_back({(float)q.x, (float)q.y});
                FPDFAnnot_AddInkStroke(a, f.data(), f.size());
                // Làm mượt nét: cong bậc hai qua trung điểm, đổi sang Bézier bậc ba.
                s += fmt(L"%.2f %.2f m\n", k[0].x, k[0].y);
                PtD cur = k[0];
                for (size_t i = 1; i + 1 < k.size(); ++i) {
                    PtD q = k[i], e{(k[i].x + k[i + 1].x) / 2, (k[i].y + k[i + 1].y) / 2};
                    s += fmt(L"%.2f %.2f %.2f %.2f %.2f %.2f c\n", cur.x + (q.x - cur.x) * 2 / 3, cur.y + (q.y - cur.y) * 2 / 3,
                             e.x + (q.x - e.x) * 2 / 3, e.y + (q.y - e.y) * 2 / 3, e.x, e.y);
                    cur = e;
                }
                s += fmt(L"%.2f %.2f l S\n", k.back().x, k.back().y);
            }
        }
        FPDFAnnot_SetAP(a, FPDF_ANNOT_APPEARANCEMODE_NORMAL, W(s));
    }
    return finishAnnot(pg, a, L"", names[(int)sh], c);
}

// Rút gọn font TrueType: chỉ giữ hình của các glyph được dùng (giữ nguyên số hiệu glyph).
// Nhờ vậy mỗi ô chữ chỉ thêm vài chục KB thay vì cả file font.
static Bytes subsetFont(const Bytes& f, std::set<unsigned> keep) {
    auto u16 = [&](size_t o) -> unsigned { return o + 2 <= f.size() ? f[o] << 8 | f[o + 1] : 0; };
    auto u32 = [&](size_t o) -> uint32_t { return u16(o) << 16 | u16(o + 2); };
    struct T { uint32_t off, len; };
    std::map<uint32_t, T> tb;
    auto tag = [](const char* t) { return (uint32_t)t[0] << 24 | t[1] << 16 | t[2] << 8 | t[3]; };
    for (unsigned i = 0; i < u16(4); ++i) {
        T t{u32(12 + i * 16 + 8), u32(12 + i * 16 + 12)};
        if ((size_t)t.off + t.len > f.size()) return f;
        tb[u32(12 + i * 16)] = t;
    }
    for (const char* n : {"glyf", "loca", "head", "maxp", "cmap", "hhea", "hmtx"}) if (!tb.count(tag(n))) return f;
    T glyf = tb[tag("glyf")], loca = tb[tag("loca")], head = tb[tag("head")];
    unsigned n = u16(tb[tag("maxp")].off + 4);
    bool lng = u16(head.off + 50) != 0;
    if (head.len < 54 || loca.len < (size_t)(n + 1) * (lng ? 4 : 2)) return f;
    auto at = [&](unsigned g) { return lng ? u32(loca.off + g * 4) : u16(loca.off + g * 2) * 2u; };
    keep.insert(0);
    std::vector<unsigned> todo(keep.begin(), keep.end());
    while (!todo.empty()) {  // kéo theo các glyph thành phần (chữ có dấu)
        unsigned g = todo.back();
        todo.pop_back();
        if (g >= n || at(g + 1) <= at(g) || (int16_t)u16(glyf.off + at(g)) >= 0) continue;
        size_t p = glyf.off + at(g) + 10;
        for (unsigned fl = 0x20; fl & 0x20;) {
            if (p + 4 > f.size()) return f;
            fl = u16(p);
            unsigned c = u16(p + 2);
            if (keep.insert(c).second) todo.push_back(c);
            p += 4 + (fl & 1 ? 4 : 2) + (fl & 8 ? 2 : fl & 0x40 ? 4 : fl & 0x80 ? 8 : 0);
        }
    }
    auto p32 = [](Bytes& b, uint32_t v) { for (int s = 24; s >= 0; s -= 8) b.push_back((uint8_t)(v >> s)); };
    auto p16 = [](Bytes& b, unsigned v) { b.push_back((uint8_t)(v >> 8)); b.push_back((uint8_t)v); };
    Bytes ng, nl;
    for (unsigned g = 0; g < n; ++g) {
        p32(nl, (uint32_t)ng.size());
        uint32_t a = at(g), b = at(g + 1);
        if (!keep.count(g) || b <= a || b > glyf.len) continue;
        ng.insert(ng.end(), f.begin() + glyf.off + a, f.begin() + glyf.off + b);
        while (ng.size() & 3) ng.push_back(0);
    }
    p32(nl, (uint32_t)ng.size());
    if (ng.empty()) ng.resize(4);
    std::map<uint32_t, Bytes> out;
    for (const char* t : {"OS/2", "cmap", "cvt ", "fpgm", "head", "hhea", "hmtx", "maxp", "name", "prep"})
        if (auto it = tb.find(tag(t)); it != tb.end()) out[it->first] = Bytes(f.begin() + it->second.off, f.begin() + it->second.off + it->second.len);
    out[tag("glyf")] = ng;
    out[tag("loca")] = nl;
    Bytes& hd = out[tag("head")];
    hd[50] = 0; hd[51] = 1;                    // loca dạng 32 bit
    hd[8] = hd[9] = hd[10] = hd[11] = 0;       // checkSumAdjustment
    Bytes& post = out[tag("post")];
    p32(post, 0x00030000);
    post.resize(32);
    Bytes r, body;
    unsigned cnt = (unsigned)out.size(), e = 0;
    while ((2u << e) <= cnt) ++e;
    p32(r, 0x00010000); p16(r, cnt); p16(r, 16u << e); p16(r, e); p16(r, cnt * 16 - (16u << e));
    for (auto& [t, b] : out) {
        uint32_t len = (uint32_t)b.size(), sum = 0;
        while (b.size() & 3) b.push_back(0);
        for (size_t i = 0; i < b.size(); i += 4) sum += (uint32_t)b[i] << 24 | b[i + 1] << 16 | b[i + 2] << 8 | b[i + 3];
        p32(r, t); p32(r, sum); p32(r, (uint32_t)(12 + cnt * 16 + body.size())); p32(r, len);
        body.insert(body.end(), b.begin(), b.end());
    }
    r.insert(r.end(), body.begin(), body.end());
    return r;
}

bool Doc::addTextLayer(const std::vector<OcrPage>& pages) {
    PdfLock l;
    std::set<wchar_t> chars{L' '};
    for (auto& p : pages) for (auto& s : p.lines) for (auto& w : s.words) chars.insert(w.text.begin(), w.text.end());
    const int EM = 1000;
    HDC dc = CreateCompatibleDC(nullptr);
    HFONT hf = CreateFontW(-EM, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, OUT_TT_ONLY_PRECIS, 0, 0, 0, L"Arial");
    HGDIOBJ old = SelectObject(dc, hf);
    DWORD n = GetFontData(dc, 0, 0, nullptr, 0);
    Bytes data(n == GDI_ERROR ? 0 : n);
    if (!data.empty()) GetFontData(dc, 0, 0, data.data(), n);
    std::set<unsigned> glyphs;
    std::map<wchar_t, int> adv;
    for (wchar_t c : chars) {
        WORD g = 0xFFFF;
        SIZE z{};
        GetGlyphIndicesW(dc, &c, 1, &g, GGI_MARK_NONEXISTING_GLYPHS);
        if (g == 0xFFFF) continue;  // font không có chữ này
        GetTextExtentPoint32W(dc, &c, 1, &z);
        glyphs.insert(g);
        adv[c] = z.cx;
    }
    SelectObject(dc, old);
    DeleteObject(hf);
    DeleteDC(dc);
    if (data.empty()) return false;
    data = subsetFont(data, glyphs);
    killFormFocus();
    pushUndo();
    FPDF_FONT font = FPDFText_LoadFont(d, data.data(), (uint32_t)data.size(), FPDF_FONT_TRUETYPE, TRUE);
    bool any = false;
    for (auto& pg : pages) {
        FPDF_PAGE p = font ? page(pg.page) : nullptr;
        if (!p) continue;
        Affine m = unitToPage(pg.page, 0);
        PtD z = pageSize(pg.page);
        bool put = false;
        for (auto& ln : pg.lines) {
            const double w = ln.box.r - ln.box.l;
            if (w <= 0) continue;
            // Hướng dòng chữ (có thể hơi nghiêng) và cỡ chữ theo chiều cao dòng, tính bằng điểm.
            double ang = std::atan2((ln.base1 - ln.base0) * z.y, w * z.x), cs = std::cos(ang), sn = std::sin(ang);
            double size = std::clamp(((ln.box.b - ln.box.t) * z.y - std::abs(ln.base1 - ln.base0) * z.y) / 1.1, 2.0, 400.0);
            for (auto& wd : ln.words) {
                std::wstring t;
                int sum = 0;
                for (wchar_t c : wd.text) if (auto it = adv.find(c); it != adv.end()) { t += c; sum += it->second; }
                if (!sum || wd.r <= wd.l) continue;
                FPDF_PAGEOBJECT o = FPDFPageObj_CreateTextObj(d, font, (float)size);
                if (!o) continue;
                FPDFTextObj_SetTextRenderMode(o, FPDF_TEXTRENDERMODE_INVISIBLE);
                FPDFText_SetText(o, W(t + L" "));
                double sx = (wd.r - wd.l) * z.x / (sum * size / EM);
                double y = ln.base0 + (ln.base1 - ln.base0) * (wd.l - ln.box.l) / w;
                PtD o0 = m.map(wd.l, y), ux = m.map(wd.l + cs / z.x, y + sn / z.y), uy = m.map(wd.l + sn / z.x, y - cs / z.y);
                FPDFPageObj_Transform(o, (ux.x - o0.x) * sx, (ux.y - o0.y) * sx, uy.x - o0.x, uy.y - o0.y, o0.x, o0.y);
                FPDFPage_InsertObject(p, o);
                put = true;
            }
        }
        if (!put || !FPDFPage_GenerateContent(p)) continue;
        any = true;
        // Bỏ bản chữ đã đọc trước đó của trang để lần sau đọc lại có chữ mới.
        if (auto it = pages_.find(pg.page); it != pages_.end() && it->second.t) { FPDFText_ClosePage(it->second.t); it->second.t = nullptr; }
        touch(pg.page);
    }
    if (font) FPDFFont_Close(font);
    return any;
}

int Doc::addText(int pg, PtD at, const std::wstring& txt, COLORREF c, double size, int rot) {
    PdfLock l;
    // Lấy dữ liệu font Arial từ Windows để nhúng, bảo đảm hiện đúng tiếng Việt.
    const int EM = 1000;
    HDC dc = CreateCompatibleDC(nullptr);
    HFONT hf = CreateFontW(-EM, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, OUT_TT_ONLY_PRECIS, 0, 0, 0, L"Arial");
    HGDIOBJ old = SelectObject(dc, hf);
    Bytes data;
    DWORD n = GetFontData(dc, 0, 0, nullptr, 0);
    if (n != GDI_ERROR && n) {
        data.resize(n);
        GetFontData(dc, 0, 0, data.data(), n);
    }
    std::vector<std::wstring> lines(1);
    for (wchar_t ch : txt) {
        if (ch == L'\n') lines.emplace_back();
        else if (ch == L'\t') lines.back() += L"    ";
        else if (ch >= 32) lines.back() += ch;
    }
    double width = 0;
    std::set<unsigned> glyphs;
    for (auto& s : lines) {
        std::vector<WORD> gi(s.size());
        GetGlyphIndicesW(dc, s.c_str(), (int)s.size(), gi.data(), 0);
        glyphs.insert(gi.begin(), gi.end());
        SIZE z{};
        GetTextExtentPoint32W(dc, s.c_str(), (int)s.size(), &z);
        width = std::max(width, z.cx * size / EM);
    }
    SelectObject(dc, old);
    DeleteObject(hf);
    DeleteDC(dc);
    if (data.empty() || width <= 0) return -1;
    data = subsetFont(data, glyphs);

    Affine m = unitToPage(pg, rot);
    double lx = std::hypot(m.a, m.b), ly = std::hypot(m.c, m.d);
    PtD ux{m.a / lx, m.b / lx}, uy{m.c / ly, m.d / ly};  // phải, xuống
    pushUndo();
    FPDF_PAGE p = page(pg);
    FPDF_ANNOTATION a = p ? FPDFPage_CreateAnnot(p, FPDF_ANNOT_STAMP) : nullptr;
    if (!a) return -1;
    double lh = size * 1.25, h = lh * lines.size() + size * .15;
    PtD q{at.x + ux.x * (width + 2) + uy.x * h, at.y + ux.y * (width + 2) + uy.y * h};
    FS_RECTF r{(float)std::min(at.x, q.x), (float)std::max(at.y, q.y), (float)std::max(at.x, q.x), (float)std::min(at.y, q.y)};
    FPDFAnnot_SetRect(a, &r);
    FPDF_FONT font = FPDFText_LoadFont(d, data.data(), (uint32_t)data.size(), FPDF_FONT_TRUETYPE, TRUE);
    bool ok = font != nullptr;
    for (size_t i = 0; ok && i < lines.size(); ++i) {
        if (lines[i].empty()) continue;
        FPDF_PAGEOBJECT o = FPDFPageObj_CreateTextObj(d, font, (float)size);
        ok = FPDFText_SetText(o, W(lines[i]));
        FPDFPageObj_SetFillColor(o, GetRValue(c), GetGValue(c), GetBValue(c), 255);
        double dy = size * .95 + lh * i;
        FPDFPageObj_Transform(o, ux.x, ux.y, -uy.x, -uy.y, at.x + ux.x + uy.x * dy, at.y + ux.y + uy.y * dy);
        ok = FPDFAnnot_AppendObject(a, o) && ok;
    }
    if (font) FPDFFont_Close(font);
    if (!ok) {
        int i = FPDFPage_GetAnnotIndex(p, a);
        FPDFPage_CloseAnnot(a);
        FPDFPage_RemoveAnnot(p, i);
        return -1;
    }
    FPDFAnnot_SetStringValue(a, "MPSize", W(fmt(L"%.1f", size)));
    return finishAnnot(pg, a, txt, "text", c);
}

static FPDF_BITMAP toBitmap(const Pixels& i) {
    FPDF_BITMAP b = FPDFBitmap_Create(i.w, i.h, TRUE);
    if (!b) return nullptr;
    auto* dst = static_cast<uint8_t*>(FPDFBitmap_GetBuffer(b));
    int st = FPDFBitmap_GetStride(b);
    for (int y = 0; y < i.h; ++y) memcpy(dst + (size_t)y * st, &i.px[(size_t)y * i.w], (size_t)i.w * 4);
    return b;
}

int Doc::addImage(int pg, RcD u, const Pixels& img, int rot) {
    if (img.px.empty()) return -1;
    PdfLock l;
    pushUndo();
    Affine m = unitToPage(pg, rot);
    FPDF_PAGE p = page(pg);
    FPDF_ANNOTATION a = p ? FPDFPage_CreateAnnot(p, FPDF_ANNOT_STAMP) : nullptr;
    if (!a) return -1;
    PtD tl = m.map(u.l, u.t), br = m.map(u.r, u.b), bl = m.map(u.l, u.b), rb = br;
    FS_RECTF r{(float)std::min(tl.x, br.x), (float)std::max(tl.y, br.y), (float)std::max(tl.x, br.x), (float)std::min(tl.y, br.y)};
    FPDFAnnot_SetRect(a, &r);
    FPDF_BITMAP b = toBitmap(img);
    FPDF_PAGEOBJECT o = FPDFPageObj_NewImageObj(d);
    bool ok = b && FPDFImageObj_SetBitmap(&p, 1, o, b);
    if (b) FPDFBitmap_Destroy(b);
    // Ảnh PDF nằm trong ô vuông đơn vị, gốc ở góc dưới trái.
    FPDFPageObj_Transform(o, rb.x - bl.x, rb.y - bl.y, tl.x - bl.x, tl.y - bl.y, bl.x, bl.y);
    ok = ok && FPDFAnnot_AppendObject(a, o);
    if (!ok) {
        int i = FPDFPage_GetAnnotIndex(p, a);
        FPDFPage_CloseAnnot(a);
        FPDFPage_RemoveAnnot(p, i);
        return -1;
    }
    return finishAnnot(pg, a, L"", "image", CLR_INVALID);
}

static std::wstring annotStr(FPDF_ANNOTATION a, const char* k) {
    return readWide([&](FPDF_WCHAR* b, unsigned long n) { return FPDFAnnot_GetStringValue(a, k, b, n); });
}

std::vector<AnnotInfo> Doc::annots(int pg) {
    PdfLock l;
    std::vector<AnnotInfo> v;
    FPDF_PAGE p = page(pg);
    if (!p) return v;
    int n = FPDFPage_GetAnnotCount(p);
    for (int i = 0; i < n; ++i) {
        FPDF_ANNOTATION a = FPDFPage_GetAnnot(p, i);
        if (!a) continue;
        int t = FPDFAnnot_GetSubtype(a);
        if (t != FPDF_ANNOT_LINK && t != FPDF_ANNOT_WIDGET && t != FPDF_ANNOT_POPUP && t != FPDF_ANNOT_UNKNOWN &&
            !(FPDFAnnot_GetFlags(a) & FPDF_ANNOT_FLAG_HIDDEN)) {
            AnnotInfo x;
            x.index = i;
            x.page = pg;
            x.subtype = t;
            FS_RECTF r{};
            FPDFAnnot_GetRect(a, &r);
            x.rect = {r.left, std::max(r.top, r.bottom), r.right, std::min(r.top, r.bottom)};
            x.text = annotStr(a, "Contents");
            x.author = annotStr(a, "T");
            x.date = annotStr(a, "M");
            x.kind = utf16to8(annotStr(a, kKind));
            unsigned R = 0, G = 0, B = 0, A = 0;
            std::wstring mc = annotStr(a, "MPColor");
            if (!mc.empty()) x.color = (COLORREF)wcstoul(mc.c_str(), nullptr, 10);
            else if (FPDFAnnot_GetColor(a, FPDFANNOT_COLORTYPE_Color, &R, &G, &B, &A)) x.color = RGB(R, G, B);
            if (x.kind == "text") x.fontSize = wcstod(annotStr(a, "MPSize").c_str(), nullptr);
            x.movable = t == FPDF_ANNOT_STAMP || t == FPDF_ANNOT_TEXT || t == FPDF_ANNOT_SQUARE || t == FPDF_ANNOT_CIRCLE ||
                        t == FPDF_ANNOT_INK || t == FPDF_ANNOT_FREETEXT;
            v.push_back(std::move(x));
        }
        FPDFPage_CloseAnnot(a);
    }
    return v;
}

int Doc::hitAnnot(int pg, PtD at, double tol) {
    auto v = annots(pg);
    for (auto it = v.rbegin(); it != v.rend(); ++it) {
        if (at.x < it->rect.l - tol || at.x > it->rect.r + tol || at.y > it->rect.t + tol || at.y < it->rect.b - tol) continue;
        if (it->subtype == FPDF_ANNOT_HIGHLIGHT || it->subtype == FPDF_ANNOT_UNDERLINE || it->subtype == FPDF_ANNOT_STRIKEOUT || it->subtype == FPDF_ANNOT_SQUIGGLY) {
            PdfLock l;
            FPDF_ANNOTATION a = FPDFPage_GetAnnot(page(pg), it->index);
            size_t n = FPDFAnnot_CountAttachmentPoints(a);
            bool in = n == 0;
            for (size_t i = 0; i < n && !in; ++i) {
                FS_QUADPOINTSF q;
                if (!FPDFAnnot_GetAttachmentPoints(a, i, &q)) continue;
                double x0 = std::min({q.x1, q.x2, q.x3, q.x4}), x1 = std::max({q.x1, q.x2, q.x3, q.x4});
                double y0 = std::min({q.y1, q.y2, q.y3, q.y4}), y1 = std::max({q.y1, q.y2, q.y3, q.y4});
                in = at.x >= x0 - tol && at.x <= x1 + tol && at.y >= y0 - tol && at.y <= y1 + tol;
            }
            FPDFPage_CloseAnnot(a);
            if (!in) continue;
        }
        return it->index;
    }
    return -1;
}

bool Doc::removeAnnot(int pg, int idx) {
    PdfLock l;
    pushUndo();
    FPDF_PAGE p = page(pg);
    if (!p || !FPDFPage_RemoveAnnot(p, idx)) return false;
    touch(pg);
    return true;
}
bool Doc::setAnnotText(int pg, int idx, const std::wstring& t, bool undoStep) {
    PdfLock l;
    if (undoStep) pushUndo();
    FPDF_ANNOTATION a = FPDFPage_GetAnnot(page(pg), idx);
    if (!a) return false;
    bool ok = FPDFAnnot_SetStringValue(a, "Contents", W(t));
    FPDFAnnot_SetStringValue(a, "M", W(pdfDate()));
    FPDFPage_CloseAnnot(a);
    touch(pg);
    return ok;
}
bool Doc::moveAnnot(int pg, int idx, RcD to) {
    PdfLock l;
    pushUndo();
    FPDF_ANNOTATION a = FPDFPage_GetAnnot(page(pg), idx);
    if (!a) return false;
    FS_RECTF o{};
    FPDFAnnot_GetRect(a, &o);
    double sx = o.right != o.left ? (to.r - to.l) / (o.right - o.left) : 1, sy = o.top != o.bottom ? (to.t - to.b) / (o.top - o.bottom) : 1;
    if (FPDFAnnot_GetSubtype(a) == FPDF_ANNOT_INK) {
        std::vector<std::vector<FS_POINTF>> st(FPDFAnnot_GetInkListCount(a));
        for (size_t i = 0; i < st.size(); ++i) {
            st[i].resize(FPDFAnnot_GetInkListPath(a, (unsigned long)i, nullptr, 0));
            FPDFAnnot_GetInkListPath(a, (unsigned long)i, st[i].data(), (unsigned long)st[i].size());
        }
        FPDFAnnot_RemoveInkList(a);
        for (auto& s : st) {
            for (auto& q : s) q = {(float)(to.l + (q.x - o.left) * sx), (float)(to.b + (q.y - o.bottom) * sy)};
            FPDFAnnot_AddInkStroke(a, s.data(), s.size());
        }
    }
    FS_RECTF r{(float)to.l, (float)to.t, (float)to.r, (float)to.b};
    bool ok = FPDFAnnot_SetRect(a, &r);
    FPDFPage_CloseAnnot(a);
    touch(pg);
    return ok;
}
bool Doc::flatten() {
    PdfLock l;
    killFormFocus();
    pushUndo();
    bool ok = true;
    for (int i = 0; i < pageCount(); ++i)
        if (FPDF_PAGE p = page(i)) ok = FPDFPage_Flatten(p, FLAT_NORMALDISPLAY) != FLATTEN_FAIL && ok;
    exitForm();
    initForm();
    structureChanged();
    return ok;
}

// ---------------------------------------------------------------- trang

bool Doc::rotatePages(const std::vector<int>& v, int q) {
    PdfLock l;
    killFormFocus();
    pushUndo();
    double n = 0;
    for (int i : v) {
        if (FPDF_PAGE p = page(i)) FPDFPage_SetRotation(p, ((FPDFPage_GetRotation(p) + q) % 4 + 4) % 4);
        report(++n / v.size());
    }
    structureChanged();
    return true;
}
bool Doc::deletePages(const std::vector<int>& v) {
    std::set<int, std::greater<int>> s(v.begin(), v.end());
    if (s.empty() || (int)s.size() >= pageCount()) return false;
    PdfLock l;
    killFormFocus();
    pushUndo();
    exitForm();
    for (int i : s) FPDFPage_Delete(d, i);
    initForm();
    structureChanged();
    return true;
}
bool Doc::movePages(const std::vector<int>& v, int dest) {
    PdfLock l;
    std::set<int> s(v.begin(), v.end());
    std::vector<int> o(s.begin(), s.end());
    int before = (int)std::count_if(o.begin(), o.end(), [&](int i) { return i < dest; });
    int at = dest - before;
    if (o.empty() || (int)o.size() >= pageCount()) return false;
    bool same = true;
    for (size_t i = 0; i < o.size(); ++i) same = same && o[i] == at + (int)i;
    if (same) return false;
    killFormFocus();
    pushUndo();
    exitForm();
    bool ok = FPDF_MovePages(d, o.data(), (unsigned long)o.size(), at);
    initForm();
    structureChanged();
    return ok;
}
bool Doc::insertBlank(int at, double w, double h) {
    PdfLock l;
    killFormFocus();
    if (pageCount()) pushUndo();
    exitForm();
    FPDF_PAGE p = FPDFPage_New(d, at, w, h);
    if (p) {
        FPDFPage_GenerateContent(p);
        FPDF_ClosePage(p);
    }
    initForm();
    structureChanged();
    return p != nullptr;
}
bool Doc::insertFrom(Doc& src, const std::vector<int>& v, int at) {
    PdfLock l;
    killFormFocus();
    src.killFormFocus();
    if (pageCount()) pushUndo();
    exitForm();
    bool ok = FPDF_ImportPagesByIndex(d, src.d, v.data(), (unsigned long)v.size(), at);
    initForm();
    structureChanged();
    return ok;
}
struct JpegSource : FPDF_FILEACCESS { const Bytes* b; };
bool Doc::insertImagePage(const Bytes& jpeg, const Pixels& img, int at, bool a4) {
    if (img.w < 1 || img.h < 1) return false;
    PdfLock l;
    killFormFocus();
    if (pageCount()) pushUndo();
    exitForm();
    // Vừa khổ A4 theo hướng ảnh. Nếu lấy khổ theo ảnh thì không phóng ảnh nhỏ quá 96 dpi.
    double W0 = img.w > img.h ? 841.89 : 595.28, H0 = img.w > img.h ? 595.28 : 841.89;
    double k = std::min(W0 / img.w, H0 / img.h);
    if (!a4) k = std::min(k, 0.75);
    double w = img.w * k, h = img.h * k, pw = a4 ? W0 : w, ph = a4 ? H0 : h;
    FPDF_PAGE p = FPDFPage_New(d, at, pw, ph);
    bool ok = false;
    if (p) {
        FPDF_PAGEOBJECT o = FPDFPageObj_NewImageObj(d);
        if (!jpeg.empty()) {
            JpegSource fa;
            fa.m_FileLen = (unsigned long)jpeg.size();
            fa.b = &jpeg;
            fa.m_Param = &fa;
            fa.m_GetBlock = [](void* q, unsigned long pos, unsigned char* buf, unsigned long n) -> int {
                const Bytes& b = *static_cast<JpegSource*>(q)->b;
                if (pos > b.size() || n > b.size() - pos) return 0;
                memcpy(buf, b.data() + pos, n);
                return 1;
            };
            ok = FPDFImageObj_LoadJpegFileInline(&p, 1, o, &fa);
            // PDFium không báo lỗi khi dữ liệu hỏng: đối chiếu lại kích thước đọc được.
            unsigned iw = 0, ih = 0;
            ok = ok && FPDFImageObj_GetImagePixelSize(o, &iw, &ih) && (int)iw == img.w && (int)ih == img.h;
        } else if (isBilevel(img)) {  // đen trắng: một kênh xám, nén rất gọn
            FPDF_BITMAP b = FPDFBitmap_CreateEx(img.w, img.h, FPDFBitmap_Gray, nullptr, 0);
            if (b) {
                auto* dst = static_cast<uint8_t*>(FPDFBitmap_GetBuffer(b));
                int st = FPDFBitmap_GetStride(b);
                for (int y = 0; y < img.h; ++y)
                    for (int x = 0; x < img.w; ++x) dst[(size_t)y * st + x] = (uint8_t)img.px[(size_t)y * img.w + x];
                ok = FPDFImageObj_SetBitmap(&p, 1, o, b);
                FPDFBitmap_Destroy(b);
            }
        } else if (FPDF_BITMAP b = img.px.empty() ? nullptr : toBitmap(img)) {
            ok = FPDFImageObj_SetBitmap(&p, 1, o, b);
            FPDFBitmap_Destroy(b);
        }
        if (ok) {
            FPDFPageObj_Transform(o, w, 0, 0, h, (pw - w) / 2, (ph - h) / 2);
            FPDFPage_InsertObject(p, o);
            FPDFPage_GenerateContent(p);
        } else FPDFPageObj_Destroy(o);
        FPDF_ClosePage(p);
        if (!ok) FPDFPage_Delete(d, at);
    }
    initForm();
    structureChanged();
    return ok;
}

// ---------------------------------------------------------------- văn bản

std::wstring Doc::rangeText(int pg, int start, int count) {
    PdfLock l;
    FPDF_TEXTPAGE t = text(pg);
    if (!t || count <= 0) return {};
    std::wstring s((size_t)count * 2 + 2, 0);  // dư chỗ cho cặp thay thế
    int n = FPDFText_GetText(t, start, count, reinterpret_cast<unsigned short*>(s.data()));
    s.resize(std::max(0, n - 1));
    std::wstring r;
    for (wchar_t c : s) {
        if (c == 2 || c == 0xFFFE) continue;  // dấu nối cuối dòng
        if (c == L'\n' && (r.empty() || r.back() != L'\r')) r += L'\r';
        r += c;
    }
    return r;
}
std::wstring Doc::pageText(int pg) {
    PdfLock l;
    FPDF_TEXTPAGE t = text(pg);
    return t ? rangeText(pg, 0, FPDFText_CountChars(t)) : std::wstring();
}
int Doc::charAt(int pg, PtD at, bool nearest) {
    FPDF_TEXTPAGE t = text(pg);
    if (!t) return -1;
    int i = FPDFText_GetCharIndexAtPos(t, at.x, at.y, 3, 3);
    if (i >= 0 || !nearest) return i;
    int n = FPDFText_CountChars(t), best = -1;
    double bd = 1e18;
    for (int k = 0; k < n; ++k) {
        double L, R, B, T;
        if (!FPDFText_GetCharBox(t, k, &L, &R, &B, &T) || (L == R && T == B)) continue;
        double dx = std::max({L - at.x, 0.0, at.x - R}), dy = std::max({B - at.y, 0.0, at.y - T});
        double dd = dx * dx + dy * dy * 16;  // ưu tiên cùng dòng
        if (dd < bd) { bd = dd; best = k; }
    }
    return best;
}
std::vector<RcD> Doc::rangeRects(int pg, int start, int count) {
    PdfLock l;
    std::vector<RcD> v;
    FPDF_TEXTPAGE t = text(pg);
    if (!t || count <= 0) return v;
    int n = FPDFText_CountRects(t, start, count);
    for (int i = 0; i < n; ++i) {
        RcD r;
        if (!FPDFText_GetRect(t, i, &r.l, &r.t, &r.r, &r.b)) continue;
        // Gộp các đoạn cùng dòng để vệt tô liền mạch.
        if (!v.empty()) {
            RcD& q = v.back();
            double ov = std::min(q.t, r.t) - std::max(q.b, r.b), h = std::min(q.t - q.b, r.t - r.b);
            if (h > 0 && ov > h * .5 && r.l >= q.l && r.l - q.r < (q.t - q.b) * 1.2) {
                q = {q.l, std::max(q.t, r.t), std::max(q.r, r.r), std::min(q.b, r.b)};
                continue;
            }
        }
        v.push_back(r);
    }
    return v;
}
void Doc::wordAt(int pg, int ch, int& start, int& count) {
    PdfLock l;
    start = ch;
    count = 1;
    FPDF_TEXTPAGE t = text(pg);
    if (!t || ch < 0) { count = 0; return; }
    auto w = [&](int i) { unsigned u = FPDFText_GetUnicode(t, i); return u == '_' || (u < 0x10000 && iswalnum((wint_t)u)) || (u >= 0x300 && u < 0x370); };
    int n = FPDFText_CountChars(t), e = ch;
    if (!w(ch)) return;
    while (start > 0 && w(start - 1)) --start;
    while (e + 1 < n && w(e + 1)) ++e;
    count = e - start + 1;
}

LinkInfo Doc::linkAt(int pg, PtD at) {
    LinkInfo r;
    FPDF_PAGE p = page(pg);
    if (!p) return r;
    if (FPDF_LINK k = FPDFLink_GetLinkAtPoint(p, at.x, at.y)) {
        FPDF_DEST ds = FPDFLink_GetDest(d, k);
        FPDF_ACTION ac = ds ? nullptr : FPDFLink_GetAction(k);
        if (!ds && ac && FPDFAction_GetType(ac) == PDFACTION_GOTO) ds = FPDFAction_GetDest(d, ac);
        if (ds) {
            r.page = FPDFDest_GetDestPageIndex(d, ds);
            r.ok = r.page >= 0;
        } else if (ac && FPDFAction_GetType(ac) == PDFACTION_URI) {
            unsigned long n = FPDFAction_GetURIPath(d, ac, nullptr, 0);
            std::string s(n, 0);
            FPDFAction_GetURIPath(d, ac, s.data(), n);
            r.uri = s.c_str();
            r.ok = !r.uri.empty();
        }
        return r;
    }
    // Địa chỉ web viết trong văn bản nhưng không có liên kết.
    FPDF_TEXTPAGE t = text(pg);
    int ch = t ? FPDFText_GetCharIndexAtPos(t, at.x, at.y, 1, 1) : -1;
    if (ch < 0) return r;
    auto good = [&](int i) { unsigned u = FPDFText_GetUnicode(t, i); return u > 32 && u < 127 && !strchr("<>\"'()[]", (int)u); };
    if (!good(ch)) return r;
    int a = ch, b = ch, n = FPDFText_CountChars(t);
    while (a > 0 && ch - a < 1000 && good(a - 1)) --a;
    while (b + 1 < n && b - ch < 1000 && good(b + 1)) ++b;
    std::string s;
    for (int i = a; i <= b; ++i) s += (char)FPDFText_GetUnicode(t, i);
    while (!s.empty() && strchr(".,;:!?", s.back())) s.pop_back();
    if (s.rfind("http://", 0) == 0 || s.rfind("https://", 0) == 0) r.uri = s;
    else if (s.rfind("www.", 0) == 0) r.uri = "https://" + s;
    r.ok = !r.uri.empty();
    return r;
}

std::wstring Doc::lineAt(int pg, PtD at, double* top) {
    PdfLock l;
    FPDF_TEXTPAGE t = text(pg);
    int c = charAt(pg, at, false);
    if (!t || c < 0) return {};
    auto brk = [&](int i) { unsigned u = FPDFText_GetUnicode(t, i); return u == '\r' || u == '\n'; };
    int a = c, b = c, n = FPDFText_CountChars(t);
    while (a > 0 && !brk(a - 1)) --a;
    while (b < n && !brk(b)) ++b;
    for (auto& r : rangeRects(pg, a, b - a)) *top = std::max(*top, r.t);
    return rangeText(pg, a, b - a);
}
std::vector<OutlineItem> Doc::outline() {
    PdfLock l;
    std::vector<OutlineItem> v;
    std::set<FPDF_BOOKMARK> seen;
    std::function<void(FPDF_BOOKMARK, int)> walk = [&](FPDF_BOOKMARK b, int depth) {
        for (; b && depth < 32 && v.size() < 20000 && seen.insert(b).second; b = FPDFBookmark_GetNextSibling(d, b)) {
            OutlineItem o;
            o.title = readWide([&](FPDF_WCHAR* p, unsigned long n) { return FPDFBookmark_GetTitle(b, p, n); });
            FPDF_DEST ds = FPDFBookmark_GetDest(d, b);
            if (!ds)
                if (FPDF_ACTION ac = FPDFBookmark_GetAction(b)) {
                    if (FPDFAction_GetType(ac) == PDFACTION_GOTO) ds = FPDFAction_GetDest(d, ac);
                    else if (FPDFAction_GetType(ac) == PDFACTION_URI) {
                        o.uri.resize(FPDFAction_GetURIPath(d, ac, nullptr, 0));
                        FPDFAction_GetURIPath(d, ac, o.uri.data(), (unsigned long)o.uri.size());
                        while (!o.uri.empty() && !o.uri.back()) o.uri.pop_back();
                    }
                }
            if (ds) {
                o.page = FPDFDest_GetDestPageIndex(d, ds);
                FPDF_BOOL hx = 0, hy = 0, hz = 0;
                FS_FLOAT x = 0, y = 0, z = 0;
                if (FPDFDest_GetLocationInPage(ds, &hx, &hy, &hz, &x, &y, &z) && hy) o.y = y;
            }
            o.depth = depth;
            o.open = FPDFBookmark_GetCount(b) > 0;
            v.push_back(o);
            walk(FPDFBookmark_GetFirstChild(d, b), depth + 1);
        }
    };
    walk(FPDFBookmark_GetFirstChild(d, nullptr), 0);
    return v;
}
std::wstring Doc::meta(const char* tag) {
    PdfLock l;
    return readWide([&](FPDF_WCHAR* b, unsigned long n) { return FPDF_GetMetaText(d, tag, b, n); });
}

// Đưa ký tự về dạng tách dấu (NFD); tuỳ chọn bỏ dấu để "tieng viet" khớp "tiếng Việt".
static std::wstring foldChar(wchar_t c, const SearchOpts& o) {
    if (c == 2 || c == 0xFFFE || c == 0xAD) return {};
    if (iswspace(c) || c == 0xA0) return L" ";
    if (!o.matchCase) c = (wchar_t)(ULONG_PTR)CharLowerW((LPWSTR)(ULONG_PTR)c);
    if (c < 0x80) return std::wstring(1, c);
    if (o.ignoreMarks) {
        if (c == 0x111) return L"d";
        if (c == 0x110) return L"D";
    }
    wchar_t b[16];
    int n = FoldStringW(MAP_COMPOSITE, &c, 1, b, 16);
    std::wstring s(b, n > 0 ? n : 0);
    if (s.empty()) s = c;
    std::wstring r;
    for (wchar_t x : s)
        if (!(o.ignoreMarks && x >= 0x300 && x < 0x370)) r += x;
    return r;
}
static std::wstring foldAll(const std::wstring& s, const SearchOpts& o, std::vector<int>* map) {
    std::wstring r;
    for (size_t i = 0; i < s.size(); ++i)
        for (wchar_t c : foldChar(s[i], o)) {
            if (c == L' ' && !r.empty() && r.back() == L' ') continue;
            r += c;
            if (map) map->push_back((int)i);
        }
    // Sắp dấu kết hợp theo thứ tự cố định để "ệ" gõ kiểu nào cũng khớp.
    if (!o.ignoreMarks)
        for (size_t i = 0; i < r.size();) {
            size_t e = i;
            while (e < r.size() && r[e] >= 0x300 && r[e] < 0x370) ++e;
            std::sort(r.begin() + i, r.begin() + e);
            i = e + 1;
        }
    return r;
}
std::vector<Hit> Doc::search(int pg, const std::wstring& needle, const SearchOpts& o) {
    std::vector<Hit> v;
    std::wstring q = foldAll(needle, o, nullptr);
    if (q.empty() || q == L" ") return v;
    FPDF_TEXTPAGE t = text(pg);
    if (!t) return v;
    int n = FPDFText_CountChars(t);
    std::wstring raw(n, 0);
    for (int i = 0; i < n; ++i) {
        unsigned u = FPDFText_GetUnicode(t, i);
        raw[i] = u && u < 0x10000 ? (wchar_t)u : 0xFFFD;
    }
    std::vector<int> map;
    std::wstring h = foldAll(raw, o, &map);
    auto clean = [](std::wstring s) { for (auto& c : s) if (c < 32) c = L' '; return s; };
    for (size_t p = h.find(q); p != std::wstring::npos; p = h.find(q, p + q.size())) {
        size_t e = p + q.size();
        if (o.wholeWord && ((p && iswalnum(h[p - 1])) || (e < h.size() && iswalnum(h[e])))) continue;
        if (!o.ignoreMarks && e < h.size() && h[e] >= 0x300 && h[e] < 0x370) continue;
        int a = map[p], b = e < h.size() ? map[e] : n;
        while (b > a + 1 && b == n && raw[b - 1] < 32) --b;
        Hit x{pg, a, std::max(1, b - a), {}, {}, {}};
        int s0 = std::max(0, a - 28);
        if (s0 > 0) while (s0 < a && raw[s0] != L' ') ++s0;
        x.before = clean(raw.substr(s0, a - s0));
        x.match = clean(raw.substr(a, x.count));
        x.after = clean(raw.substr(std::min(n, a + x.count), 60));
        v.push_back(std::move(x));
    }
    return v;
}

// ---------------------------------------------------------------- vẽ

struct Pause : IFSDK_PAUSE { bool on; };
bool Doc::render(int pg, int pw, int ph, int x, int y, int w, int h, int rot, PageColors pc, bool print, bool inter, Pixels& out) {
    FPDF_PAGE p = page(pg);
    out.w = w;
    out.h = h;
    out.px.assign((size_t)w * h, 0xFFFFFFFFu);
    if (!p) return true;
    FPDF_BITMAP b = FPDFBitmap_CreateEx(w, h, FPDFBitmap_BGRx, out.px.data(), w * 4);
    if (!b) return true;
    int fl = FPDF_ANNOT | (print ? FPDF_PRINTING : 0);
    bool done = true;
    if (inter) {
        Pause ps;
        ps.version = 1;
        ps.user = nullptr;
        ps.NeedToPauseNow = [](IFSDK_PAUSE*) -> FPDF_BOOL { return g_uiWaiting > 0; };
        done = FPDF_RenderPageBitmap_Start(b, p, -x, -y, pw, ph, rot & 3, fl, &ps) != FPDF_RENDER_TOBECONTINUED;
        FPDF_RenderPage_Close(p);
    } else FPDF_RenderPageBitmap(b, p, -x, -y, pw, ph, rot & 3, fl);
    if (done && form) FPDF_FFLDraw(form, b, p, -x, -y, pw, ph, rot & 3, fl);
    FPDFBitmap_Destroy(b);
    if (done) applyPageColors(out.px.data(), out.px.size(), pc);
    return done;
}

int Doc::formFieldAt(int pg, PtD at) {
    FPDF_PAGE p = page(pg);
    return p && form ? FPDFPage_HasFormFieldAtPoint(form, p, at.x, at.y) : -1;
}
