// Bộ đọc JSON tối thiểu.
#pragma once
#include "doc.h"
#include <cstring>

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
