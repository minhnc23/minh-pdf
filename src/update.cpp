// Kiểm tra và tải bản cập nhật từ GitHub Releases.
#include "app.h"
#include <winhttp.h>
#include <bcrypt.h>
#include <algorithm>

#ifdef MP_UPDATE_TEST  // chỉ dùng khi kiểm thử với máy chủ giả lập
static const wchar_t* kHost = L"127.0.0.1"; static const int kPort = 8099; static const DWORD kTls = 0;
static const std::string kAsset = "http://127.0.0.1:8099/";
#else
static const wchar_t* kHost = L"api.github.com"; static const int kPort = 443; static const DWORD kTls = WINHTTP_FLAG_SECURE;
static const std::string kAsset = "https://github.com/" + utf16to8(MP_REPO) + "/releases/download/";
#endif

struct Http { HINTERNET h = nullptr; ~Http() { if (h) WinHttpCloseHandle(h); } };

static bool get(const std::wstring& host, int port, const std::wstring& path, DWORD tls, std::function<bool(const char*, DWORD, DWORD)> sink, DWORD* status) {
    Http s, c, r;
    s.h = WinHttpOpen(L"MinhPDF/" MP_VERSION_W, WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0);
    if (!s.h) s.h = WinHttpOpen(L"MinhPDF/" MP_VERSION_W, WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, nullptr, nullptr, 0);
    if (!s.h) return false;
    WinHttpSetTimeouts(s.h, 10000, 10000, 15000, 30000);
    c.h = WinHttpConnect(s.h, host.c_str(), (INTERNET_PORT)port, 0);
    if (!c.h) return false;
    r.h = WinHttpOpenRequest(c.h, L"GET", path.c_str(), nullptr, nullptr, nullptr, tls);
    if (!r.h) return false;
    if (!WinHttpSendRequest(r.h, L"Accept: application/vnd.github+json, application/octet-stream\r\n", (DWORD)-1, nullptr, 0, 0, 0) || !WinHttpReceiveResponse(r.h, nullptr)) return false;
    DWORD n = 4, total = 0;
    *status = 0;
    WinHttpQueryHeaders(r.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, status, &n, nullptr);
    n = 4;
    WinHttpQueryHeaders(r.h, WINHTTP_QUERY_CONTENT_LENGTH | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &total, &n, nullptr);
    if (*status != 200) return true;
    std::vector<char> b(65536);
    for (;;) {
        DWORD got = 0;
        if (!WinHttpReadData(r.h, b.data(), (DWORD)b.size(), &got)) return false;
        if (!got) return true;
        if (!sink(b.data(), got, total)) return false;
    }
}

// ---- Bộ đọc JSON tối thiểu
struct J {
    enum { Null, Str, Arr, Obj, Other } t = Null;
    std::string s;
    std::vector<J> a;
    std::vector<std::pair<std::string, J>> o;
    const J& operator[](const char* k) const { static J none; for (auto& p : o) if (p.first == k) return p.second; return none; }
};
struct JP {
    const std::string& s; size_t i = 0; int depth = 0; bool bad = false;
    void ws() { while (i < s.size() && strchr(" \t\r\n", s[i])) ++i; }
    std::string str() {
        std::string r;
        for (++i; i < s.size() && s[i] != '"'; ++i) {
            if (s[i] != '\\') { r += s[i]; continue; }
            if (++i >= s.size()) break;
            char c = s[i];
            if (c == 'n') r += '\n'; else if (c == 't') r += '\t'; else if (c == 'r') r += '\r'; else if (c == 'b' || c == 'f') r += ' ';
            else if (c == 'u') {
                std::wstring w;
                w += (wchar_t)strtoul(s.substr(i + 1, 4).c_str(), nullptr, 16);
                i += 4;
                if (w[0] >= 0xD800 && w[0] < 0xDC00 && i + 6 < s.size() && s[i + 1] == '\\' && s[i + 2] == 'u') { w += (wchar_t)strtoul(s.substr(i + 3, 4).c_str(), nullptr, 16); i += 6; }
                r += utf16to8(w);
            } else r += c;
        }
        if (i >= s.size()) bad = true; else ++i;
        return r;
    }
    J val() {
        J v;
        ws();
        if (i >= s.size() || ++depth > 64) { bad = true; return v; }
        char c = s[i];
        if (c == '"') { v.t = J::Str; v.s = str(); }
        else if (c == '{' || c == '[') {
            char e = c == '{' ? '}' : ']';
            v.t = c == '{' ? J::Obj : J::Arr;
            ++i; ws();
            if (i < s.size() && s[i] == e) ++i;
            else for (;;) {
                std::string k;
                if (c == '{') {
                    ws();
                    if (i >= s.size() || s[i] != '"') { bad = true; break; }
                    k = str(); ws();
                    if (i >= s.size() || s[i] != ':') { bad = true; break; }
                    ++i;
                }
                J x = val();
                if (bad) break;
                if (c == '{') v.o.emplace_back(k, std::move(x)); else v.a.push_back(std::move(x));
                ws();
                if (i < s.size() && s[i] == ',') { ++i; continue; }
                if (i < s.size() && s[i] == e) { ++i; break; }
                bad = true; break;
            }
        } else {
            v.t = J::Other;
            while (i < s.size() && !strchr(",]} \t\r\n", s[i])) v.s += s[i++];
            if (v.s.empty()) bad = true;
        }
        --depth;
        return v;
    }
};

static bool newer(const std::string& a, const char* b) {
    int x[3]{}, y[3]{};
    sscanf(a.c_str() + (!a.empty() && (a[0] == 'v' || a[0] == 'V')), "%d.%d.%d", x, x + 1, x + 2);
    sscanf(b, "%d.%d.%d", y, y + 1, y + 2);
    return std::lexicographical_compare(y, y + 3, x, x + 3);
}

void updateCheck(bool manual) {
    std::thread([manual] {
        auto* u = new UpdateInfo;
        u->manual = manual;
        std::string body;
        DWORD st = 0;
        bool ok = get(kHost, kPort, L"/repos/" MP_REPO L"/releases/latest", kTls, [&](const char* p, DWORD n, DWORD) { body.append(p, n); return body.size() < (4u << 20); }, &st);
        if (!ok) u->error = T(L"Không kết nối được tới GitHub. Hãy kiểm tra mạng.", L"Could not reach GitHub. Check your connection.");
        else if (st == 404) u->error = T(L"Chưa có bản phát hành công khai nào.", L"No public release is available yet.");
        else if (st != 200) u->error = std::wstring(T(L"GitHub trả về lỗi ", L"GitHub returned error ")) + std::to_wstring(st) + L".";
        else {
            JP p{body};
            J j = p.val();
            std::string tag = j["tag_name"].s;
            for (auto& a : j["assets"].a) {
                std::string n = a["name"].s, url = a["browser_download_url"].s, dg = a["digest"].s;
                if (n.size() > 9 && n.substr(n.size() - 9) == "Setup.exe" && url.rfind(kAsset, 0) == 0 && dg.rfind("sha256:", 0) == 0 && dg.size() == 71) {
                    u->url = utf8to16(url);
                    u->sha256 = utf8to16(dg.substr(7));
                }
            }
            if (p.bad || tag.empty()) u->error = T(L"Dữ liệu cập nhật không hợp lệ.", L"Invalid update data.");
            else {
                u->ok = true;
                u->newer = newer(tag, MP_VERSION);
                u->version = utf8to16(tag[0] == 'v' ? tag.substr(1) : tag);
                u->notes = utf8to16(j["body"].s);
                if (u->newer && u->url.empty()) { u->ok = false; u->error = T(L"Bản mới chưa có bộ cài hợp lệ.", L"The new release has no valid installer."); }
            }
        }
        if (!PostMessageW(hMain, WM_APP_UPDATE, 0, (LPARAM)u)) delete u;
    }).detach();
}

struct Sha {
    BCRYPT_ALG_HANDLE a = nullptr; BCRYPT_HASH_HANDLE h = nullptr;
    Sha() { BCryptOpenAlgorithmProvider(&a, BCRYPT_SHA256_ALGORITHM, nullptr, 0); if (a) BCryptCreateHash(a, &h, nullptr, 0, nullptr, 0, 0); }
    ~Sha() { if (h) BCryptDestroyHash(h); if (a) BCryptCloseAlgorithmProvider(a, 0); }
    void add(const char* p, DWORD n) { if (h) BCryptHashData(h, (PUCHAR)p, n, 0); }
    std::wstring hex() {
        UCHAR d[32]{};
        if (!h || BCryptFinishHash(h, d, 32, 0) < 0) return L"";
        std::wstring s;
        for (UCHAR c : d) { wchar_t b[3]; swprintf(b, 3, L"%02x", c); s += b; }
        return s;
    }
};

// wParam: phần trăm (0..100), 101 = xong (lParam = đường dẫn), 102 = lỗi (lParam = thông báo)
void updateDownload(const UpdateInfo& u) {
    std::thread([u] {
        wchar_t tmp[MAX_PATH];
        GetTempPathW(MAX_PATH, tmp);
        std::wstring ver;
        for (wchar_t c : u.version) if (iswalnum(c) || c == L'.') ver += c;
        std::wstring f = std::wstring(tmp) + L"MinhPDF-" + ver + L"-Setup.exe";
        std::wstring rest = u.url.substr(u.url.find(L"://") + 3);
        size_t sl = rest.find(L'/');
        std::wstring host = rest.substr(0, sl), path = rest.substr(sl);
        if (size_t c = host.find(L':'); c != std::wstring::npos) host.resize(c);
        HANDLE h = CreateFileW(f.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
        Sha sha;
        DWORD st = 0, done = 0, last = 0;
        bool ok = h != INVALID_HANDLE_VALUE && get(host, kPort, path, kTls, [&](const char* p, DWORD n, DWORD total) {
            DWORD put;
            sha.add(p, n);
            done += n;
            DWORD pc = total ? (DWORD)(done * 100ull / total) : 0;
            if (pc != last) PostMessageW(hMain, WM_APP_DOWNLOAD, last = pc, 0);
            return WriteFile(h, p, n, &put, nullptr) && put == n && done < (200u << 20);
        }, &st) && st == 200;
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
        std::wstring err;
        if (!ok) err = T(L"Tải bản cập nhật không thành công.", L"The update download failed.");
        else if (_wcsicmp(sha.hex().c_str(), u.sha256.c_str())) err = T(L"File tải về không khớp mã kiểm tra nên đã bị huỷ.", L"The downloaded file failed its checksum and was discarded.");
        if (!err.empty()) DeleteFileW(f.c_str());
        PostMessageW(hMain, WM_APP_DOWNLOAD, err.empty() ? 101 : 102, (LPARAM)_wcsdup((err.empty() ? f : err).c_str()));
    }).detach();
}
