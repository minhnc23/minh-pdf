// Khai báo chung của phần giao diện.
#pragma once
#include "doc.h"
#include <commctrl.h>
#include <deque>
#include <list>
#include <set>
#include <thread>
#include <condition_variable>
#include "icons.h"
#include "version.h"

#ifndef MP_REPO
#define MP_REPO L"minhnc23/minh-pdf"
#endif
#define APP_NAME L"Minh PDF"

enum {
    WM_APP_TILE = WM_APP + 1, WM_APP_SCAN, WM_APP_UPDATE, WM_APP_DOWNLOAD, WM_APP_SPEECH, WM_APP_OPENFILES, WM_APP_LOSTEDIT, WM_APP_OCR, WM_APP_ASK
};

enum class Tool { Select, Hand, Snapshot, Highlight, Underline, Strike, Squiggly, Note, Text, Pen, Eraser, Rect, Ellipse, Line, Arrow, Image, Measure, Area };

enum Cmd {
    C_FILEMENU = 1000, C_OPEN, C_SAVE, C_SAVEAS, C_PRINT, C_CLOSE, C_EXIT, C_UNDO, C_REDO, C_COPY, C_SELALL, C_DELETE,
    C_FIND, C_FINDNEXT, C_FINDPREV, C_ZOOMIN, C_ZOOMOUT, C_FITW, C_FITP, C_ACTUAL, C_GOTO, C_PREVPAGE, C_NEXTPAGE,
    C_NEXTTAB, C_PREVTAB, C_FULL, C_SIDEBAR, C_RIBBON, C_ESC,
    C_SIGN, C_WIDTH, C_FONTSIZE, C_ROTL, C_ROTR, C_ROTPAGES, C_INSBLANK, C_INSFILE, C_INSIMG, C_DELPAGES, C_EXTRACT, C_SPLIT, C_SPLITN, C_MERGE, C_IMG2PDF, C_OCR, C_OUTLINE, C_ADDBM, C_RENBM, C_DELBM, C_ASKNAME,
    C_CONT, C_TWOUP, C_VIEWROT, C_NIGHT, C_SEPIA, C_DARKUI, C_READ, C_EXPIMG, C_EXPTXT, C_ATTACH, C_FLATTEN, C_UNLOCK, C_PROPS,
    C_SETTINGS, C_UPDATE, C_ABOUT, C_EDITANNOT, C_LANG, C_AUTOUPD, C_PRINTFIT, C_DEFAULTAPP, C_CLEARRECENT,
    C_TOOL0 = 1200, C_COLOR0 = 1300, C_COLORMORE = 1320, C_RECENT0 = 1400, C_POPUP0 = 2000
};

struct Theme {
    COLORREF bg, bar, text, dim, line, hover, active, accent, accentText, canvas, field;
};
extern Theme th;
extern bool g_dark, g_english;
extern bool g_askName;  // hỏi tên ngay sau khi thêm chú thích
void setAskName(bool on);
extern HINSTANCE g_inst;
extern HWND hMain, hTop, hSide, hView, hStat;
extern int g_dpi;
inline int S(double v) { return (int)(v * g_dpi / 96.0 + (v >= 0 ? .5 : -.5)); }
inline const wchar_t* T(const wchar_t* vi, const wchar_t* en) { return g_english ? en : vi; }

// ---- ui.cpp
enum FontId { F_UI, F_BOLD, F_SMALL, F_TITLE, F_COUNT };
HFONT font(FontId f);
void uiInit();
void uiDpi(int dpi);
void setTheme(bool dark);
void themeWindow(HWND h);
void fill(HDC dc, const RECT& r, COLORREF c);
void roundRect(HDC dc, const RECT& r, int rad, COLORREF fillc, int alpha = 255, COLORREF line = CLR_INVALID);
void icon(HDC dc, int id, int x, int y, int size, COLORREF c);
void text(HDC dc, const std::wstring& s, RECT r, COLORREF c, FontId f = F_UI, UINT fmt = DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
int textWidth(const std::wstring& s, FontId f);
struct BackBuffer {
    PAINTSTRUCT ps; HDC win, dc; HBITMAP bm; HGDIOBJ old; HWND h; RECT rc;
    explicit BackBuffer(HWND w);
    ~BackBuffer();
};
struct Field {
    enum Type { Label, Edit, Pass, Multi, Check, Combo, Folder } type;  // Folder: ô nhập kèm nút chọn thư mục
    std::wstring label, value;
    std::vector<std::wstring> options;
    int sel = 0;
    int rows = 0;  // chiều cao ô nhiều dòng, 0: mặc định
    std::function<std::wstring(const std::vector<std::wstring>&)> derive;  // tính lại nội dung khi ô khác đổi, tới khi người dùng tự sửa ô này
    bool touched = false;
};
bool form(HWND owner, const std::wstring& title, std::vector<Field>& f, const std::wstring& ok = L"OK", const std::wstring& cancel = L"");
void tip(HWND w, const std::wstring& s);  // chuỗi rỗng: ẩn
void drawBar(HDC dc, RECT r, double frac);  // âm: chưa biết phần trăm, thanh chạy qua lại
// Thanh tiến trình cho việc chạy trên luồng chính; chỉ hiện khi việc kéo dài. Lồng nhau thì chỉ cái ngoài cùng hiện.
class Progress {
public:
    explicit Progress(const std::wstring& title, bool canStop = false);
    ~Progress();
    void step(int i, int n, const std::wstring& text = L"");  // bắt đầu bước i trong n bước
    bool stopped() const;
private:
    struct Impl;
    std::unique_ptr<Impl> p_;
};
struct ProgressPause { ProgressPause(); ~ProgressPause(); void* s_ = nullptr; };  // tạm ẩn khi hỏi người dùng
int message(const std::wstring& s, UINT flags = MB_ICONINFORMATION);
std::vector<std::wstring> pickFiles(bool pdf, bool multi);
std::wstring pickSave(const std::wstring& name, const wchar_t* filter, const wchar_t* ext);
std::wstring pickFolder(const std::wstring& title, HWND owner = nullptr);
struct MenuItem { int cmd; std::wstring label; bool checked = false; bool enabled = true; };
int popup(const std::vector<MenuItem>& items, POINT screen, bool alignRight = false);
bool loadImage(const std::wstring& path, Pixels& out, int* orientation = nullptr, bool metaOnly = false, int frame = 0);
int imageFrames(const std::wstring& path);  // số trang trong file ảnh (TIFF nhiều trang), 0 nếu không đọc được
bool encodeJpeg(const Pixels& p, Bytes& out);
bool isImageFile(const std::wstring& path);
bool savePng(const std::wstring& path, const Pixels& p);
bool drawSignature(HWND owner, Pixels& out);
void whiteToAlpha(Pixels& p);
void setClipText(const std::wstring& s);
std::wstring getClipText();
void setClipImage(const Pixels& p);
std::wstring dataDir();
int regInt(const wchar_t* name, int def);
void regSet(const wchar_t* name, int v);
std::wstring regStr(const wchar_t* name);
void regSet(const wchar_t* name, const std::wstring& v);
std::wstring pretty(double v, int digits = 0);

// ---- renderer.cpp
struct TileKey {
    Doc* doc; int page, pw, ph, x, y, rot, colors;
    auto operator<=>(const TileKey&) const = default;
};
struct TileReq { TileKey k; std::shared_ptr<Doc> doc; int w, h, rev, structure; bool thumb; };
struct TileDone { TileReq q; Pixels px; };
struct ScanJob {
    enum Kind { Search, Comments } kind;
    std::shared_ptr<Doc> doc; int token, next, left, structure; std::wstring needle; SearchOpts opt;
};
struct ScanDone { ScanJob::Kind kind; int token, page; bool last; std::vector<Hit> hits; std::vector<AnnotInfo> annots; };
void rendererStart();
void rendererStop();
void rendererWant(std::vector<TileReq> tiles, std::vector<TileReq> thumbs);
void rendererScan(ScanJob j);
void rendererCancelScan(ScanJob::Kind k, Doc* d);

// ---- update.cpp
struct UpdateInfo { bool ok = false, newer = false, manual = false; std::wstring version, notes, url, sha256, error; };
void updateCheck(bool manual);
void updateDownload(const UpdateInfo& u);

// ---- proc.cpp
struct Child {
    HANDLE proc = nullptr, job = nullptr, in = nullptr, out = nullptr;
    // env: khối biến môi trường Unicode, rỗng thì kế thừa
    bool start(const std::wstring& cmdline, const std::wstring& dir, const std::wstring& env = {});
    bool write(const void* p, size_t n);
    void closeIn();
    bool line(std::string& s);  // đọc một dòng, false khi hết
    void kill();
    int wait(DWORD ms);
    Child() = default;
    Child(const Child&) = delete;
    ~Child();
private:
    std::string buf;
    size_t scan = 0;
};

// ---- ocr.cpp
bool ocrBusy();
void ocrStart(std::shared_ptr<Doc> d, std::vector<int> pages);
void ocrStop();
std::shared_ptr<Doc> ocrMessage(WPARAM w, LPARAM l);

// ---- assist.cpp
extern HWND hAsk;
void askCreate(HWND parent);
void askTheme();
void askFocus();
void askStop();
void askMessage(LPARAM l);

// ---- print.cpp
void printDoc(std::shared_ptr<Doc> d, int cur, bool fit);

// ---- view.cpp
struct Tab {
    std::shared_ptr<Doc> doc;
    double zoom = 1;
    int fit = 1;            // 0 tuỳ ý, 1 vừa chiều ngang, 2 vừa trang
    int rot = 0;
    bool cont = true, two = false;
    double sx = 0, sy = 0;  // vị trí cuộn (px)
    int cur = 0;
    std::vector<RcD> pr;    // l,t = góc trên trái; r,b = rộng, cao (px)
    std::vector<char> vis;
    double W = 0, H = 0;
    int structure = -1;
    // chọn chữ
    int selP0 = -1, selC0 = 0, selP1 = -1, selC1 = 0;
    // chú thích được chọn
    AnnotInfo ann;
    // tìm kiếm
    std::wstring needle;
    std::vector<Hit> hits;
    int hit = -1, searchToken = 0, searched = 0;
    bool searching = false;
    // bình luận
    std::vector<AnnotInfo> notes;
    int notesToken = 0, notesStructure = -1;
    // mục lục
    bool outlineLoaded = false;
    std::vector<OutlineItem> outline;
    // thumbnail
    std::set<int> thumbSel;
    int thumbAnchor = 0;
    double sideScroll[4]{};
    std::vector<int> back;  // lịch sử nhảy trang
};
extern std::vector<std::unique_ptr<Tab>> tabs;
extern int curTab;
inline Tab* tab() { return curTab >= 0 && curTab < (int)tabs.size() ? tabs[curTab].get() : nullptr; }
extern Tool g_tool;
extern COLORREF g_color, g_markColor;
extern double g_width, g_fontSize;
extern PageColors g_pageColors;
extern bool g_full;
void viewRegister();
void viewLayout(bool keep = true);
void viewScrollTo(double x, double y);
void viewGoto(int page, double unitY = 0, bool history = false);
void viewZoom(double z, POINT* at = nullptr);
void viewFit(int mode);
void viewInvalidate();
void viewTileDone(TileDone* t);
void viewForget(Doc* d);
void viewSetTool(Tool t);
void viewShowHit();
void viewCopy();
void viewSelectAll();
bool viewHasSel();
void viewClearSel();
bool viewApplyMark(Mark m);
void viewDeleteAnnot();
void viewEditAnnot();
void viewCommitText();
void viewSetImage(Pixels p);
bool viewFormKey(UINT msg, WPARAM w);
std::wstring viewSelText();
void viewSelectAnnot(const AnnotInfo& a);
const Pixels* viewThumb(Tab* t, int page, int w, int h, std::vector<TileReq>& want);
void viewSetThumbs(std::vector<TileReq> v);

// ---- side.cpp
void sideRegister();
void sideShow(int panel);
void sideRefresh();
void sideDocChanged();     // đổi tab hoặc đổi tài liệu
void sideCurPage();
void sideStartSearch();
void sideNextHit(int dir);
void sidePageEdited(int page);
void sideScanDone(ScanDone* d);
void sideFocusFind();
void sideLayout();
extern int g_sidePanel;    // -1: ẩn
extern int g_sideWidth;

// ---- main.cpp
void cmd(int id);
void updateUi();
void openPath(const std::wstring& p);
void openMany(const std::vector<std::wstring>& v);  // PDF mở thành thẻ, ảnh được ghép thành một PDF
void bookmarkAdd(int page, double y, std::wstring name);  // y: toạ độ trang, -1: đầu trang
void bookmarkRename(int index);
void bookmarkDelete(int index);
void layoutMain();
void status(const std::wstring& s);
void statusJob(int id, const std::wstring& text, double frac);  // việc chạy nền ở thanh trạng thái; text rỗng: xong
void openUri(const std::string& u);
struct Recent { std::wstring path; int page = 0; double zoom = 1; int fit = 1; };
extern std::vector<Recent> recents;
std::vector<int> targetPages();
bool nightTone();
