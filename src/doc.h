// Lõi tài liệu PDF: bọc PDFium, không phụ thuộc giao diện.
#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include "fpdfview.h"
#include "fpdf_annot.h"
#include "fpdf_attachment.h"
#include "fpdf_doc.h"
#include "fpdf_edit.h"
#include "fpdf_flatten.h"
#include "fpdf_formfill.h"
#include "fpdf_fwlevent.h"
#include "fpdf_ppo.h"
#include "fpdf_progressive.h"
#include "fpdf_save.h"
#include "fpdf_signature.h"
#include "fpdf_text.h"

// PDFium không an toàn đa luồng: mọi lời gọi phải giữ khoá này.
// Luồng giao diện dùng PdfLock (luồng vẽ sẽ nhường); luồng nền dùng PdfBgLock.
extern std::recursive_mutex g_pdfMutex;
extern std::atomic<int> g_uiWaiting;
extern std::atomic<ULONGLONG> g_uiLast;
struct PdfLock {
    PdfLock() { ++g_uiWaiting; g_pdfMutex.lock(); --g_uiWaiting; }
    ~PdfLock() { g_uiLast = GetTickCount64(); g_pdfMutex.unlock(); }
    PdfLock(const PdfLock&) = delete;
};
// Dành cho thao tác rê chuột: bỏ qua nếu luồng nền đang bận.
struct PdfTryLock {
    bool ok;
    PdfTryLock() : ok(g_pdfMutex.try_lock()) {}
    ~PdfTryLock() { if (ok) g_pdfMutex.unlock(); }
    PdfTryLock(const PdfTryLock&) = delete;
};

struct PtD { double x = 0, y = 0; };
struct RcD { double l = 0, t = 0, r = 0, b = 0; };
struct Affine {
    double a = 1, b = 0, c = 0, d = 1, e = 0, f = 0;  // x' = a x + c y + e ; y' = b x + d y + f
    PtD map(double x, double y) const { return {a * x + c * y + e, b * x + d * y + f}; }
    Affine inverse() const;
};

using Bytes = std::vector<uint8_t>;
struct Pixels { int w = 0, h = 0; std::vector<uint32_t> px; };

enum class Mark { Highlight, Underline, Strike, Squiggly };
enum class Shape { Rect, Ellipse, Line, Arrow, Ink };
enum class PageColors { Normal, Night, Sepia };
enum class OpenResult { Ok, Password, Failed };

struct AnnotInfo {
    int index = -1, page = -1, subtype = 0;
    RcD rect;  // toạ độ trang: t > b
    std::wstring text, author, date;
    std::string kind;  // "text", "image", "line"... cho chú thích dạng Stamp do phần mềm tạo
    COLORREF color = CLR_INVALID;
    double fontSize = 0;
    bool movable = false;
};
// Báo phần việc đã xong (0..1, âm: chưa biết) cho giao diện; trả true khi người dùng bấm Dừng. Có thể rỗng.
extern bool (*g_report)(double);
inline bool report(double f) { return g_report && g_report(f); }
struct OutlineItem { std::wstring title; int page = -1; int depth = 0; bool open = false; double y = -1; std::string uri; };  // y: toạ độ trang, -1 nếu không rõ; page = -1: không trỏ tới trang (uri nếu là liên kết web)
struct Hit { int page = 0, start = 0, count = 0; std::wstring before, match, after; };
struct LinkInfo { int page = -1; std::string uri; bool ok = false; };
// Kết quả nhận dạng chữ; toạ độ trong [0,1] theo khung trang, gốc trên trái.
struct OcrWord { double l, r; std::wstring text; };
struct OcrLine { RcD box; double base0, base1; std::vector<OcrWord> words; };  // base: chân chữ ở mép trái, mép phải
struct OcrPage { int page = 0; std::vector<OcrLine> lines; };
struct SearchOpts { bool matchCase = false, wholeWord = false, ignoreMarks = true; };

class Doc : public std::enable_shared_from_this<Doc> {
public:
    ~Doc();
    std::wstring path;      // rỗng nếu là tài liệu mới chưa lưu
    std::wstring title;     // tên hiển thị trên tab
    FPDF_DOCUMENT d = nullptr;
    FPDF_FORMHANDLE form = nullptr;
    std::atomic<bool> closed{false};
    std::atomic<int> structure{0};          // tăng khi trang được thêm, xoá, di chuyển
    std::function<void(int page)> onInvalidate;  // page = -1: toàn bộ
    std::function<void(int cursor)> onCursor;
    std::function<int(int ms, TimerCallback)> onSetTimer;
    std::function<void(int id)> onKillTimer;
    std::function<void(int page)> onGotoPage;
    std::function<void(const std::string&)> onUri;

    OpenResult open(const std::wstring& file, const std::string& password);
    OpenResult openBytes(Bytes data, const std::string& password);
    bool createEmpty();
    int pageCount() const { return (int)sizes_.size(); }
    PtD pageSize(int i) const { return i >= 0 && i < (int)sizes_.size() ? sizes_[i] : PtD{612, 792}; }
    FPDF_PAGE page(int i);
    FPDF_TEXTPAGE text(int i);
    int indexOf(FPDF_PAGE p) const;
    int pageRev(int i) const;
    // Ánh xạ (u,v) trong [0,1] của trang đã xoay theo khung nhìn sang toạ độ trang.
    const Affine& unitToPage(int i, int viewRot);

    bool modified() const { return rev_ != savedRev_; }
    void touch(int page);
    void structureChanged();

    bool saveTo(const std::wstring& file, bool removeSecurity, std::wstring* err);
    bool saveBytes(Bytes& out, DWORD flags);
    void pushUndo();
    bool canUndo() const; bool canRedo() const { return !redo_.empty(); }
    bool undo(); bool redo();

    // Chú thích
    int addMark(int page, Mark m, const std::vector<RcD>& rects, COLORREF c, const std::wstring& text);
    int addNote(int page, PtD at, const std::wstring& text, COLORREF c, int viewRot);
    int addShape(int page, Shape s, const std::vector<std::vector<PtD>>& strokes, COLORREF c, double width);
    int addText(int page, PtD at, const std::wstring& text, COLORREF c, double size, int viewRot);
    int addImage(int page, RcD unitRect, const Pixels& bgra, int viewRot);
    std::vector<AnnotInfo> annots(int page);
    int hitAnnot(int page, PtD at, double tol);
    bool removeAnnot(int page, int index);
    bool setAnnotText(int page, int index, const std::wstring& text, bool undoStep = true);
    bool moveAnnot(int page, int index, RcD rect);
    bool flatten();
    bool addTextLayer(const std::vector<OcrPage>& pages);  // chữ vô hình đè lên ảnh scan để tìm và sao chép

    // Trang
    bool rotatePages(const std::vector<int>& pages, int quarter);
    bool deletePages(const std::vector<int>& pages);
    bool movePages(const std::vector<int>& pages, int dest);
    bool insertBlank(int at, double w, double h);
    bool insertFrom(Doc& src, const std::vector<int>& pages, int at);
    // Thêm trang ảnh từ dữ liệu JPEG (nhúng nguyên bản) hoặc từ điểm ảnh. img luôn cho biết kích thước.
    bool insertImagePage(const Bytes& jpeg, const Pixels& img, int at, bool a4);

    // Đọc
    std::wstring pageText(int page);
    std::wstring lineAt(int page, PtD at, double* top);  // dòng chữ tại điểm bấm, rỗng nếu không có
    std::wstring rangeText(int page, int start, int count);
    int charAt(int page, PtD at, bool nearest);
    std::vector<RcD> rangeRects(int page, int start, int count);
    void wordAt(int page, int ch, int& start, int& count);
    LinkInfo linkAt(int page, PtD at);
    std::vector<OutlineItem> outline();
    std::vector<OutlineItem> guessOutline();  // đoán mục lục từ cỡ chữ, cách đánh số và trang mục lục in sẵn
    bool setOutline(const std::vector<OutlineItem>& items);  // thay toàn bộ mục lục; tài liệu có mật khẩu thì trả false
    std::vector<Hit> search(int page, const std::wstring& needle, const SearchOpts& o);
    std::wstring meta(const char* tag);

    // Vẽ vùng (x,y,w,h) của trang có kích thước pw x ph. Trả false nếu bị ngắt.
    bool render(int page, int pw, int ph, int x, int y, int w, int h, int rot, PageColors pc,
                bool forPrint, bool interruptible, Pixels& out);
    int focusPage = -1;  // trang đang có ô nhập liệu được chọn
    void killFormFocus();
    int formFieldAt(int page, PtD at);  // -1 nếu không có

private:
    struct Snapshot { std::shared_ptr<Bytes> data; int rev; int structure; };
    struct PageH { FPDF_PAGE p = nullptr; FPDF_TEXTPAGE t = nullptr; unsigned use = 0; };
    struct FormInfo : FPDF_FORMFILLINFO { Doc* self; } fi_{};
    FPDF_FILEACCESS access_{};
    HANDLE file_ = INVALID_HANDLE_VALUE;
    std::shared_ptr<Bytes> mem_;
    std::string password_;
    std::vector<PtD> sizes_;
    std::map<int, PageH> pages_;
    std::vector<int> revs_;
    std::map<int, Affine> affine_;
    std::vector<Snapshot> undo_, redo_;
    unsigned tick_ = 0;
    int rev_ = 0, savedRev_ = 0, nextRev_ = 1;
    size_t fileSize_ = 0;

    void closePages();
    void closeDoc();
    void initForm();
    void exitForm();
    void loadSizes();
    void trim(int keep);
    bool restore(Snapshot s);
    int finishAnnot(int page, FPDF_ANNOTATION a, const std::wstring& text, const char* kind, COLORREF c);
    static int readBlock(void* p, unsigned long pos, unsigned char* buf, unsigned long size);
};

void pdfInit();
void cleanScan(Pixels& p, bool blackWhite);
bool isBilevel(const Pixels& p);
std::wstring utf8to16(const std::string& s);
std::string utf16to8(const std::wstring& s);
bool parsePageRange(const std::wstring& s, int count, std::vector<int>& out);
void applyPageColors(uint32_t* p, size_t n, PageColors pc);
