// Mục lục (bookmark): đoán từ nội dung tài liệu và ghi vào file.
#include "doc.h"
#include <algorithm>
#include <cmath>
#include <cwctype>
#include <set>

// Hàm của thư viện C chỉ hiểu chữ Latinh cơ bản, nên dùng hàm của Windows cho chữ Việt.
static wchar_t lower(wchar_t c) { return (wchar_t)(ULONG_PTR)CharLowerW((LPWSTR)(ULONG_PTR)(WORD)c); }
static wchar_t upper(wchar_t c) { return (wchar_t)(ULONG_PTR)CharUpperW((LPWSTR)(ULONG_PTR)(WORD)c); }
static bool alpha(wchar_t c) { return IsCharAlphaW(c); }
static bool digit(wchar_t c) { return c >= L'0' && c <= L'9'; }

namespace {
struct Line {
    std::wstring s;
    int page = 0;
    double l = 0, r = 0, t = 0, b = 0, size = 0;  // toạ độ trang; size: chiều cao chữ
    bool bold = false, margin = false, toc = false;
};

std::wstring trim(std::wstring s) {
    std::wstring r;
    for (wchar_t c : s) {
        if (c == 0xA0 || c < 32) c = L' ';
        if (c == 0xAD || c == 0xFFFE || (c == L' ' && (r.empty() || r.back() == L' '))) continue;
        r += c;
    }
    while (!r.empty() && r.back() == L' ') r.pop_back();
    return r;
}
// Dạng để so khớp: bỏ dấu, chữ thường, chỉ giữ chữ và số.
std::wstring plain(const std::wstring& s) {
    std::wstring d(s.size() * 4 + 4, 0);
    int n = NormalizeString(NormalizationD, s.c_str(), (int)s.size(), d.data(), (int)d.size());
    d.resize(std::max(0, n));
    std::wstring r;
    for (wchar_t c : d) {
        if (c == 0x111 || c == 0x110) c = L'd';
        if ((alpha(c) || digit(c)) && !(c >= 0x300 && c < 0x370)) r += (wchar_t)lower(c);
    }
    return r;
}
int letters(const std::wstring& s) { return (int)std::count_if(s.begin(), s.end(), [](wchar_t c) { return alpha(c); }); }
bool caps(const std::wstring& s) {
    int up = 0, low = 0;
    for (wchar_t c : s) if (alpha(c)) { if (lower(c) != c) ++up; else if (upper(c) != c) ++low; }
    return up >= 3 && low == 0;
}
bool roman(const std::wstring& s) { return !s.empty() && s.size() <= 7 && s.find_first_not_of(L"IVXLC") == std::wstring::npos; }

// Loại tiêu đề theo cách đánh số. rank nhỏ hơn là cấp cao hơn.
struct Kind { int rank = -1; bool strong = false, bare = false; };  // strong: có dấu ngăn sau số; bare: chỉ có nhãn và số
Kind kindOf(const std::wstring& s) {
    static const struct { const wchar_t* w; int rank; bool number; } kw[] = {
        {L"phần", 0, true}, {L"part", 0, true}, {L"chương", 10, true}, {L"chapter", 10, true}, {L"phụ lục", 10, true}, {L"appendix", 10, true}, {L"annex", 10, true},
        {L"bài", 15, true}, {L"mục", 20, true}, {L"section", 20, true}, {L"điều", 30, true}, {L"article", 30, true},
        {L"mục lục", 10, false}, {L"lời mở đầu", 10, false}, {L"lời nói đầu", 10, false}, {L"lời cảm ơn", 10, false}, {L"lời cam đoan", 10, false}, {L"mở đầu", 10, false}, {L"tóm tắt", 10, false},
        {L"kết luận", 10, false}, {L"kết luận và kiến nghị", 10, false}, {L"kiến nghị", 10, false}, {L"tài liệu tham khảo", 10, false}, {L"phụ lục", 10, false}, {L"danh mục hình", 10, false}, {L"danh mục hình ảnh", 10, false},
        {L"danh mục bảng", 10, false}, {L"danh mục bảng biểu", 10, false}, {L"danh mục từ viết tắt", 10, false}, {L"danh mục các từ viết tắt", 10, false}, {L"danh mục chữ viết tắt", 10, false},
        {L"table of contents", 10, false}, {L"contents", 10, false}, {L"abstract", 10, false}, {L"preface", 10, false}, {L"introduction", 10, false}, {L"conclusion", 10, false}, {L"conclusions", 10, false},
        {L"references", 10, false}, {L"bibliography", 10, false}, {L"acknowledgements", 10, false}, {L"acknowledgments", 10, false}, {L"appendices", 10, false}};
    std::wstring low = s;
    for (auto& c : low) c = lower(c);
    Kind k;
    for (auto& w : kw) {
        size_t n = wcslen(w.w);
        if (low.compare(0, n, w.w)) continue;
        if (!w.number) {
            size_t e = low.find_last_not_of(L" .:");
            if (e + 1 == n) return {w.rank, true, false};
            continue;
        }
        if (n >= s.size() || s[n] != L' ') continue;
        size_t e = s.find_first_of(L" .:-–—)", n + 1);
        std::wstring num = s.substr(n + 1, e == std::wstring::npos ? e : e - n - 1);
        bool digits = !num.empty() && num.size() <= 4 && std::all_of(num.begin(), num.end(), digit);
        bool dl = num.size() >= 2 && num.size() <= 4 && digit(num[0]);  // 5a, 12b
        if (!digits && !dl && !roman(num) && !(num.size() == 1 && IsCharUpperW(num[0]))) continue;
        // Phụ lục 01.2, Chương 2.1...: bỏ qua phần số phụ
        while (e != std::wstring::npos && e + 1 < s.size() && s[e] == L'.' && digit(s[e + 1])) e = s.find_first_of(L" .:-–—)", e + 1);
        size_t f = e == std::wstring::npos ? s.size() : s.find_first_not_of(L" .:-–—)", e);
        k.rank = w.rank;
        k.bare = f == std::wstring::npos || f >= s.size();
        k.strong = k.bare || s.substr(e, f - e).find_first_of(L".:-–—)") != std::wstring::npos;
        return k;
    }
    size_t sp = s.find(L' ');
    if (sp == std::wstring::npos || sp > 12) return k;
    std::wstring h = s.substr(0, sp);
    bool end = h.back() == L'.' || h.back() == L')';
    if (end) h.pop_back();
    if (h.empty()) return k;
    if (digit(h[0])) {
        int parts = 1;
        size_t run = 0;
        for (wchar_t c : h) {
            if (digit(c)) { if (++run > 2) return k; }
            else if (c == L'.' && run) { ++parts; run = 0; }
            else return k;
        }
        if (!run || (parts == 1 && !end) || parts > 5) return k;
        k.rank = 40 + parts;
        k.strong = parts > 1;
        return k;
    }
    if (end && roman(h)) return {22, false, false};
    if (end && h.size() == 1 && IsCharUpperW(h[0])) return {24, false, false};
    return k;
}
double median(std::vector<double> v) {
    if (v.empty()) return 0;
    std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end());
    return v[v.size() / 2];
}
// Tách "Tiêu đề ........ 12" thành tiêu đề và số trang.
bool tocLine(const std::wstring& s, std::wstring& title, int& page) {
    size_t e = s.size();
    while (e && digit(s[e - 1])) --e;
    if (e == s.size() || s.size() - e > 4 || !e) return false;
    size_t k = e;
    int dots = 0;
    while (k && wcschr(L" .…_·‥", s[k - 1])) { --k; if (s[k] != L' ') dots += s[k] == L'…' ? 3 : 1; }
    if (dots < 3 || k < 2) return false;
    title = trim(s.substr(0, k));
    page = _wtoi(s.c_str() + e);
    return letters(title) >= 2;
}
}  // namespace

static std::vector<Line> readLines(FPDF_TEXTPAGE tp, int pg, double H) {
    std::vector<Line> v;
    int n = tp ? FPDFText_CountChars(tp) : 0, bold = 0, cnt = 0;
    Line c;
    std::vector<double> sz;
    auto flush = [&] {
        c.s = trim(c.s);
        if (!c.s.empty() && cnt) {
            c.page = pg;
            c.size = median(sz);
            c.bold = bold * 10 > cnt * 7;
            double mid = (c.t + c.b) / 2;
            c.margin = mid > H * .93 || mid < H * .07;
            v.push_back(c);
        }
        c = {};
        sz.clear();
        bold = cnt = 0;
    };
    for (int i = 0; i < n; ++i) {
        unsigned u = FPDFText_GetUnicode(tp, i);
        if (u == '\r' || u == '\n') { flush(); continue; }
        if (u < 32 || u > 0xFFFF) continue;
        double l, r, b, t;
        if (u != ' ' && u != 0xA0 && FPDFText_GetCharBox(tp, i, &l, &r, &b, &t) && r > l) {
            FS_RECTF q{};
            FPDFText_GetLooseCharBox(tp, i, &q);
            double h = std::abs(q.top - q.bottom);
            if (cnt && (t < c.b - h * .3 || b > c.t + h * .3)) flush();
            if (!cnt) { c.l = l; c.r = r; c.t = t; c.b = b; }
            c.l = std::min(c.l, l); c.r = std::max(c.r, r); c.t = std::max(c.t, t); c.b = std::min(c.b, b);
            if (h > 0) sz.push_back(h);
            ++cnt;
            int w = FPDFText_GetFontWeight(tp, i);
            if (w >= 600) ++bold;
            else {
                char f[128] = "";
                int fl = 0;
                FPDFText_GetFontInfo(tp, i, f, sizeof f, &fl);
                if (strstr(f, "Bold") || strstr(f, "bold") || strstr(f, "Black") || (fl & 0x40000)) ++bold;
            }
        }
        c.s += (wchar_t)u;
    }
    flush();
    // Ghép các mẩu nằm cùng một hàng: số trang trong mục lục, số thứ tự đứng rời.
    for (size_t i = 0; i + 1 < v.size();) {
        Line &a = v[i], &b = v[i + 1];
        bool row = std::abs((a.t + a.b) - (b.t + b.b)) / 2 < std::max(a.size, b.size) * .35 && b.l >= a.r - 1;
        bool num = std::all_of(b.s.begin(), b.s.end(), [](wchar_t x) { return digit(x) || wcschr(L" .…_", x); });
        if (row && (num || b.l - a.r < a.size * 2.5)) {
            a.s += L" " + b.s;
            a.r = b.r; a.t = std::max(a.t, b.t); a.b = std::min(a.b, b.b);
            a.bold = a.bold && (b.bold || num);
            v.erase(v.begin() + i + 1);
        } else ++i;
    }
    return v;
}

std::vector<OutlineItem> Doc::guessOutline() {
    PdfLock l;
    const int N = pageCount();
    std::vector<Line> all;
    std::vector<int> tocOf(N, 0);
    for (int p = 0; p < N; ++p) {
        if (report((double)p / N)) return {};
        auto v = readLines(text(p), p, FPDF_GetPageHeightF(page(p)));
        std::wstring t;
        int k = 0;
        for (auto& x : v) if (tocLine(x.s, t, k)) { x.toc = true; ++tocOf[p]; }
        all.insert(all.end(), v.begin(), v.end());
    }
    // Đầu trang, chân trang: dòng ở lề lặp lại trên nhiều trang.
    std::map<std::wstring, std::set<int>> rep;
    auto noDigits = [](std::wstring s) { std::erase_if(s, [](wchar_t c) { return digit(c) || c == L' '; }); return s; };
    for (auto& x : all) if (x.margin) rep[noDigits(x.s)].insert(x.page);
    std::erase_if(all, [&](const Line& x) { return x.margin && (rep[noDigits(x.s)].size() >= 3 || letters(x.s) == 0); });

    // Cỡ chữ thân bài: cỡ chiếm nhiều ký tự nhất.
    std::map<int, size_t> hist;
    for (auto& x : all) hist[(int)std::lround(x.size * 2)] += x.s.size();
    double body = 0;
    size_t best = 0;
    for (auto& [k, c] : hist) if (c > best) { best = c; body = k / 2.0; }
    if (body <= 0) return {};

    struct Head { std::wstring s; int page, rank; double y, size; };
    std::vector<Head> heads;
    size_t used = 0;
    for (size_t i = 0; i < all.size(); ++i) {
        const Line& x = all[i];
        if (i < used || x.toc || letters(x.s) < 2 || x.s.size() > 160) continue;
        Kind k = kindOf(x.s);
        if (tocOf[x.page] >= 4 && k.rank != 10) continue;
        const bool big = x.size > body * 1.18, up = caps(x.s), last = !wcschr(L",;", x.s.back());
        bool ok = false;
        if (k.rank >= 40) ok = last && (x.bold || big || up);
        else if (k.rank == 22 || k.rank == 24) ok = last && (x.bold || big || up);
        else if (k.rank >= 0) ok = (k.strong && (last || x.bold)) || x.bold || big || up;
        else ok = big && last && x.s.size() < 120 && x.size > body * 1.22;
        // "Điều 5. ..." trong câu văn: chữ thường nối tiếp dòng trước thì không phải tiêu đề.
        if (ok && k.rank >= 0 && !IsCharUpperW(x.s[0]) && !digit(x.s[0])) ok = false;
        if (!ok) continue;
        Head h{x.s, x.page, k.rank, x.t, x.size};
        // Nối dòng tên chương nằm dưới dòng "CHƯƠNG 1", và tiêu đề dài bị xuống dòng.
        size_t j = i + 1;
        bool bare = k.bare;
        for (int n = 0; n < 3 && j < all.size(); ++n, ++j) {
            const Line& y = all[j];
            if (y.page != x.page || y.toc || kindOf(y.s).rank >= 0 || letters(y.s) < 2 || h.s.size() + y.s.size() > 200 || all[j - 1].b - y.t > y.size * (bare ? 2.5 : .9)) break;
            const bool same = std::abs(y.size - x.size) < x.size * .06 && y.bold == x.bold;
            const bool title = y.bold || y.size > body * 1.1 || caps(y.s);
            if (bare ? !title : !(same && (x.bold || big) && caps(y.s) == up)) break;
            h.s += (bare ? L": " : L" ") + y.s;
            bare = false;
        }
        used = j;
        heads.push_back(h);
    }

    // Tiêu đề không đánh số: xếp cấp theo cỡ chữ so với các tiêu đề có đánh số.
    std::map<int, std::vector<double>> byRank;
    for (auto& h : heads) if (h.rank >= 0) byRank[h.rank].push_back(h.size);
    if (byRank.empty()) {
        std::vector<double> z;
        for (auto& h : heads) if (std::none_of(z.begin(), z.end(), [&](double q) { return std::abs(q - h.size) < h.size * .06; })) z.push_back(h.size);
        std::sort(z.rbegin(), z.rend());
        for (auto& h : heads) for (size_t i = 0; i < z.size(); ++i) if (std::abs(z[i] - h.size) < h.size * .06) { h.rank = 10 + (int)i; break; }
        std::erase_if(heads, [](const Head& h) { return h.rank > 12 || h.rank < 0; });
    } else {
        for (auto& h : heads) {
            if (h.rank >= 0) continue;
            for (auto& [r, v] : byRank) if (r < 50 && h.size >= median(v) * .97) { h.rank = r; break; }
        }
        // Chữ to ở trang bìa thường là tên tài liệu, tên đơn vị: không đưa vào.
        std::erase_if(heads, [](const Head& h) { return h.rank < 0; });
        std::erase_if(heads, [&](const Head& h) { return h.page == 0 && N > 3 && kindOf(h.s).rank < 0; });
    }

    // Có trang mục lục in sẵn: lấy tên và cấp từ đó, dò trang thật bằng độ lệch số trang.
    struct Toc { std::wstring s; int printed; double x; };
    std::vector<Toc> toc;
    std::wstring carry;
    for (size_t i = 0; i < all.size(); ++i) {
        const Line& x = all[i];
        if (tocOf[x.page] < 4) continue;
        std::wstring t;
        int k = 0;
        if (tocLine(x.s, t, k)) {
            // Mục dài hai dòng: dòng đầu không có số trang.
            if (!carry.empty() && kindOf(t).rank < 0) t = carry + L" " + t;
            toc.push_back({t, k, x.l});
            carry.clear();
        } else carry = kindOf(x.s).rank >= 0 && !kindOf(x.s).bare && letters(x.s) > 6 && plain(x.s) != L"mucluc" ? x.s : L"";
    }
    // Danh mục hình, danh mục bảng không phải mục lục.
    std::erase_if(toc, [](const Toc& t) { std::wstring p = plain(t.s); return (!p.compare(0, 4, L"hinh") || !p.compare(0, 4, L"bang") || !p.compare(0, 6, L"figure") || !p.compare(0, 5, L"table")) && t.s.find_first_of(L"0123456789") < 9; });
    std::vector<OutlineItem> out;
    std::vector<int> rank;
    if (toc.size() >= 4) {
        std::vector<std::pair<std::wstring, const Line*>> idx;
        for (auto& x : all) if (tocOf[x.page] < 4 && x.s.size() < 200) idx.push_back({plain(x.s), &x});
        std::map<int, int> vote;
        auto match = [&](const std::wstring& a, const std::wstring& b) { return b.size() >= 4 && (a == b || (b.size() >= 8 && a.size() >= 8 && (!a.compare(0, b.size(), b) || !b.compare(0, a.size(), a)))); };
        std::vector<std::wstring> key;
        for (auto& t : toc) key.push_back(plain(t.s));
        for (size_t i = 0; i < toc.size(); ++i) {
            std::set<int> pages;
            for (auto& [p, x] : idx) if (match(p, key[i])) pages.insert(x->page);
            if (pages.size() <= 3) for (int p : pages) ++vote[p + 1 - toc[i].printed];
        }
        int off = 0, top = 0;
        for (auto& [o, c] : vote) if (c > top) { top = c; off = o; }
        if (top >= 3 || top * 2 >= (int)toc.size()) {
            for (size_t i = 0; i < toc.size(); ++i) {
                OutlineItem o;
                o.title = toc[i].s;
                o.page = std::clamp(toc[i].printed + off - 1, 0, N - 1);
                for (int d : {0, 1, -1}) {
                    for (auto& [p, x] : idx) if (x->page == o.page + d && match(p, key[i])) { o.y = x->t; break; }
                    if (o.y >= 0) { o.page += d; break; }
                }
                int r = kindOf(o.title).rank;
                if (r < 0) {  // không đánh số: cùng lề trái với mục nào thì cùng cấp với mục đó
                    r = 10;
                    for (size_t q = 0; q < toc.size(); ++q) if (int z = kindOf(toc[q].s).rank; z >= 0 && std::abs(toc[q].x - toc[i].x) < 3) { r = z; break; }
                }
                out.push_back(o);
                rank.push_back(r);
            }
            // Thêm chương, phụ lục có trong bài nhưng thiếu ở mục lục in sẵn.
            for (auto& h : heads) {
                if (h.rank > 10 || kindOf(h.s).rank < 0) continue;
                std::wstring p = plain(h.s);
                std::wstring lab = plain(h.s.substr(0, h.s.find_first_of(L".:")));
                bool dup = std::any_of(key.begin(), key.end(), [&](auto& q) { return match(q, p) || (lab.size() >= 6 && !q.compare(0, lab.size(), lab) && (q.size() == lab.size() || !digit(q[lab.size()]))); });
                if (dup) continue;
                size_t at = 0;
                while (at < out.size() && (out[at].page < h.page || (out[at].page == h.page && out[at].y >= h.y))) ++at;
                OutlineItem o;
                o.title = h.s; o.page = h.page; o.y = h.y;
                out.insert(out.begin() + at, o);
                rank.insert(rank.begin() + at, h.rank);
            }
        }
    }
    if (out.empty()) for (auto& h : heads) {
        OutlineItem o;
        o.title = h.s; o.page = h.page; o.y = h.y;
        if (!out.empty() && out.back().page == o.page && plain(out.back().title) == plain(o.title)) continue;
        out.push_back(o);
        rank.push_back(h.rank);
    }
    std::vector<int> st;
    for (size_t i = 0; i < out.size(); ++i) {
        while (!st.empty() && st.back() >= rank[i]) st.pop_back();
        out[i].depth = (int)st.size();
        out[i].open = st.empty();
        if (out[i].y >= 0) out[i].y += 6;  // chừa một khoảng nhỏ phía trên tiêu đề
        st.push_back(rank[i]);
    }
    return out;
}

// ---------------------------------------------------------------- ghi mục lục
// PDFium chỉ đọc được mục lục. Vì vậy: nhờ PDFium ghi ra bản đầy đủ, rồi nối thêm phần cập nhật
// (chuẩn "incremental update") gồm catalog mới và các đối tượng mục lục.
namespace {
struct Raw {
    const Bytes& b;
    std::map<int, size_t> off;
    int root = 0, size = 0;
    size_t start = 0;
    std::string info, id;

    static bool ws(uint8_t c) { return c == 0 || c == 9 || c == 10 || c == 12 || c == 13 || c == 32; }
    static bool delim(uint8_t c) { return strchr("()<>[]{}/%", c) != nullptr && c; }
    void skip(size_t& i) const {
        while (i < b.size()) {
            if (ws(b[i])) ++i;
            else if (b[i] == '%') while (i < b.size() && b[i] != 10 && b[i] != 13) ++i;
            else break;
        }
    }
    bool is(size_t i, const char* s) const { size_t n = strlen(s); return i + n <= b.size() && !memcmp(&b[i], s, n); }
    // Bỏ qua đúng một giá trị (kể cả "5 0 R").
    bool value(size_t& i, int depth = 0) const {
        skip(i);
        if (i >= b.size() || depth > 60) return false;
        if (is(i, "<<") || b[i] == '[') {
            bool d = b[i] == '<';
            i += d ? 2 : 1;
            for (;;) {
                skip(i);
                if (i >= b.size()) return false;
                if (d ? is(i, ">>") : b[i] == ']') { i += d ? 2 : 1; return true; }
                if (!value(i, depth + 1)) return false;
            }
        }
        if (b[i] == '(') {
            int k = 0;
            for (; i < b.size(); ++i) {
                if (b[i] == '\\') ++i;
                else if (b[i] == '(') ++k;
                else if (b[i] == ')' && !--k) { ++i; return true; }
            }
            return false;
        }
        if (b[i] == '<') { while (i < b.size() && b[i] != '>') ++i; return ++i <= b.size(); }
        size_t s = i;
        if (b[i] == '/') ++i;
        while (i < b.size() && !ws(b[i]) && !delim(b[i])) ++i;
        if (i == s) return false;
        if (isdigit(b[s])) {
            size_t k = i;
            int g = 0;
            skip(k);
            while (k < b.size() && isdigit(b[k])) { ++k; ++g; }
            if (g) { skip(k); if (k < b.size() && b[k] == 'R' && (k + 1 == b.size() || ws(b[k + 1]) || delim(b[k + 1]))) i = k + 1; }
        }
        return true;
    }
    // Tìm khoá ở tầng ngoài cùng của từ điển bắt đầu tại i.
    bool find(size_t i, const char* key, size_t& from, size_t& to, size_t* keyAt = nullptr) const {
        skip(i);
        if (!is(i, "<<")) return false;
        i += 2;
        for (;;) {
            skip(i);
            if (i >= b.size() || is(i, ">>") || b[i] != '/') return false;
            size_t k = i;
            if (!value(i)) return false;
            std::string name(b.begin() + k + 1, b.begin() + i);
            skip(i);
            from = i;
            if (!value(i)) return false;
            to = i;
            if (name == key) { if (keyAt) *keyAt = k; return true; }
        }
    }
    int num(size_t i) const { skip(i); int v = 0; bool any = false; while (i < b.size() && isdigit(b[i])) { v = v * 10 + b[i++] - '0'; any = true; } return any ? v : -1; }
    std::string str(size_t a, size_t z) const { return {b.begin() + a, b.begin() + z}; }
    // Vị trí từ điển của đối tượng n.
    bool object(int n, size_t& i) const {
        auto it = off.find(n);
        if (it == off.end()) return false;
        i = it->second;
        if (num(i) != n) return false;
        if (!value(i)) return false;   // số hiệu
        if (!value(i)) return false;   // thế hệ
        skip(i);
        if (!is(i, "obj")) return false;
        i += 3;
        skip(i);
        return true;
    }
    bool parse() {
        size_t i = b.size() > 2048 ? b.size() - 2048 : 0, at = 0, f, t;
        for (; i + 9 < b.size(); ++i) if (is(i, "startxref")) at = i;
        if (!at) return false;
        start = (size_t)num(at + 9);
        size_t x = start;
        std::set<size_t> seen;
        for (bool first = true; ; first = false) {
            if (x >= b.size() || !seen.insert(x).second) return false;
            skip(x);
            if (!is(x, "xref")) return false;
            x += 4;
            for (skip(x); x < b.size() && isdigit(b[x]); skip(x)) {
                int a = num(x);
                value(x);
                int n = num(x);
                value(x);
                if (a < 0 || n < 0) return false;
                for (int k = 0; k < n; ++k) {
                    skip(x);
                    if (x + 18 > b.size()) return false;
                    if (b[x + 17] == 'n') off.emplace(a + k, (size_t)strtoull(str(x, x + 10).c_str(), nullptr, 10));
                    x += 18;
                }
            }
            if (!is(x, "trailer")) return false;
            x += 7;
            skip(x);
            if (find(x, "Encrypt", f, t)) return false;
            if (first) {
                if (!find(x, "Root", f, t)) return false;
                root = num(f);
                if (!find(x, "Size", f, t)) return false;
                size = num(f);
                if (find(x, "Info", f, t)) info = str(f, t);
                if (find(x, "ID", f, t)) id = str(f, t);
            }
            if (!find(x, "Prev", f, t)) return true;
            x = (size_t)num(f);
        }
    }
    bool pages(int n, std::vector<int>& out, std::set<int>& seen) const {
        size_t i, f, t;
        if (!seen.insert(n).second || !object(n, i)) return false;
        if (!find(i, "Kids", f, t)) { out.push_back(n); return true; }
        // Kids có thể là tham chiếu tới một mảng riêng.
        if (b[f] != '[') { if (!object(num(f), f)) return false; }
        if (b[f] != '[') return false;
        for (++f; skip(f), f < b.size() && b[f] != ']';) {
            int k = num(f);
            if (k < 0 || !value(f) || !pages(k, out, seen)) return false;
        }
        return true;
    }
};
std::string hexBytes(const std::string& s) {
    std::string r = "<";
    char h[4];
    for (unsigned char c : s) { snprintf(h, 4, "%02X", c); r += h; }
    return r + ">";
}
std::string hexText(const std::wstring& s) {
    std::string r = "<FEFF";
    char h[8];
    for (wchar_t c : s) { snprintf(h, 8, "%04X", (unsigned)c); r += h; }
    return r + ">";
}
}  // namespace

bool Doc::setOutline(const std::vector<OutlineItem>& items) {
    PdfLock l;
    killFormFocus();
    Bytes b;
    if (!saveBytes(b, FPDF_NO_INCREMENTAL)) return false;
    Raw r{b, {}, 0, 0, 0, {}, {}};
    size_t cat, f, t;
    std::vector<int> pg;
    std::set<int> seen;
    if (!r.parse() || !r.object(r.root, cat) || !r.find(cat, "Pages", f, t) || !r.pages(r.num(f), pg, seen) || (int)pg.size() != pageCount()) return false;

    // Catalog mới: giữ nguyên mọi khoá, thay /Outlines.
    size_t end = cat;
    if (!r.value(end)) return false;
    std::string c = r.str(cat, end);
    size_t key;
    if (r.find(cat, "Outlines", f, t, &key)) c.erase(key - cat, t - key);
    const int first = r.size, n = (int)items.size();
    if (n) {
        std::string add = " /Outlines " + std::to_string(first) + " 0 R";
        if (!r.find(cat, "PageMode", f, t)) add += " /PageMode /UseOutlines";
        c.insert(c.size() - 2, add + " ");
    }
    // Quan hệ cha, anh em, con.
    std::vector<int> par(n, -1), prev(n, -1), next(n, -1), kid(n, -1), lastKid(n, -1), count(n, 0), st;
    int top = -1, topLast = -1, topCount = 0;
    for (int i = 0; i < n; ++i) {
        size_t dep = std::min<size_t>(std::max(0, items[i].depth), st.size());
        st.resize(dep);
        par[i] = dep ? st.back() : -1;
        int& ls = par[i] >= 0 ? lastKid[par[i]] : topLast;
        int& fs = par[i] >= 0 ? kid[par[i]] : top;
        prev[i] = ls;
        if (ls >= 0) next[ls] = i; else fs = i;
        ls = i;
        ++(par[i] >= 0 ? count[par[i]] : topCount);
        st.push_back(i);
    }
    // Số mục đang hiện: cộng dồn từ dưới lên qua các mục đang mở.
    std::vector<int> vis(n);
    for (int i = n - 1; i >= 0; --i) { vis[i] += count[i]; if (par[i] >= 0 && items[i].open) vis[par[i]] += vis[i]; if (par[i] < 0 && items[i].open) topCount += vis[i]; }
    auto ref = [&](int i) { return std::to_string(first + 1 + i) + " 0 R"; };

    if (!b.empty() && b.back() != '\n') b.push_back('\n');
    std::vector<std::pair<int, size_t>> xref;
    auto put = [&](int num, const std::string& s) {
        xref.push_back({num, b.size()});
        std::string o = std::to_string(num) + " 0 obj\n" + s + "\nendobj\n";
        b.insert(b.end(), o.begin(), o.end());
    };
    std::vector<std::string> obj;
    for (int i = 0; i < n; ++i) {
        const OutlineItem& o = items[i];
        int p = std::clamp(o.page, 0, pageCount() - 1);
        char y[32] = "null";
        if (o.y >= 0 && FPDFPage_GetRotation(page(p)) == 0) snprintf(y, 32, "%d", (int)std::ceil(o.y));
        std::string s = "<< /Title " + hexText(o.title) + " /Parent " + (par[i] >= 0 ? ref(par[i]) : std::to_string(first) + " 0 R") + (o.page >= 0 ? " /Dest [" + std::to_string(pg[p]) + " 0 R /XYZ null " + y + " null]" : o.uri.empty() ? "" : " /A << /S /URI /URI " + hexBytes(o.uri) + " >>");
        if (prev[i] >= 0) s += " /Prev " + ref(prev[i]);
        if (next[i] >= 0) s += " /Next " + ref(next[i]);
        if (kid[i] >= 0) s += " /First " + ref(kid[i]) + " /Last " + ref(lastKid[i]) + " /Count " + std::to_string(o.open ? vis[i] : -vis[i]);
        obj.push_back(s + " >>");
    }
    // Từ đây b thay đổi: r chỉ còn dùng các giá trị đã đọc ra.
    put(r.root, c);
    if (n) {
        put(first, "<< /Type /Outlines /First " + ref(top) + " /Last " + ref(topLast) + " /Count " + std::to_string(topCount) + " >>");
        for (int i = 0; i < n; ++i) put(first + 1 + i, obj[i]);
    }
    size_t at = b.size();
    std::string x = "xref\n";
    char e[32];
    snprintf(e, 32, "%d 1\n%010llu 00000 n\r\n", r.root, (unsigned long long)xref[0].second);
    x += e;
    if (n) {
        x += std::to_string(first) + " " + std::to_string(n + 1) + "\n";
        for (size_t i = 1; i < xref.size(); ++i) { snprintf(e, 32, "%010llu 00000 n\r\n", (unsigned long long)xref[i].second); x += e; }
    }
    x += "trailer\n<< /Size " + std::to_string(n ? first + n + 1 : r.size) + " /Root " + std::to_string(r.root) + " 0 R /Prev " + std::to_string(r.start);
    if (!r.info.empty()) x += " /Info " + r.info;
    if (!r.id.empty()) x += " /ID " + r.id;
    x += " >>\nstartxref\n" + std::to_string(at) + "\n%%EOF\n";
    b.insert(b.end(), x.begin(), x.end());

    // Mở thử và đối chiếu trước khi dùng.
    {
        Doc probe;
        if (probe.openBytes(b, "") != OpenResult::Ok || probe.pageCount() != pageCount()) return false;
        auto v = probe.outline();
        if (v.size() != items.size()) return false;
        for (int i = 0; i < n; ++i) if (v[i].title != items[i].title || v[i].uri != items[i].uri || v[i].page != std::clamp(items[i].page, -1, pageCount() - 1)) return false;
    }
    pushUndo();
    int rev = nextRev_++;
    closeDoc();
    if (openBytes(std::move(b), "") != OpenResult::Ok) return false;
    rev_ = rev;
    for (int& q : revs_) ++q;
    if (onInvalidate) onInvalidate(-1);
    return true;
}
