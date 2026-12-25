// Xử lý ảnh scan: cân lại nền giấy bị tối hoặc loang sáng, và chuyển đen trắng.
#include "doc.h"
#include <algorithm>

static int luma(uint32_t c) { return (int)((c & 255) * 29 + (c >> 8 & 255) * 150 + (c >> 16 & 255) * 77) >> 8; }

bool isBilevel(const Pixels& p) {
    for (uint32_t c : p.px) {
        if (c != 0xFF000000u && c != 0xFFFFFFFFu) return false;
    }
    return !p.px.empty();
}

void cleanScan(Pixels& p, bool blackWhite) {
    if (p.w < 1 || p.h < 1) return;
    for (auto& c : p.px) {  // ảnh trong suốt: đặt lên nền trắng
        uint32_t a = c >> 24;
        if (a == 255) continue;
        auto m = [&](int s) { return ((c >> s & 255) * a + 255 * (255 - a)) / 255 << s; };
        c = 0xFF000000u | m(0) | m(8) | m(16);
    }
    // Độ sáng nền giấy của từng ô: mức sáng mà 90% điểm ảnh trong ô không vượt quá.
    const int B = std::max(16, std::max(p.w, p.h) / 48);
    const int gw = (p.w + B - 1) / B, gh = (p.h + B - 1) / B;
    std::vector<int> bg((size_t)gw * gh);
    for (int gy = 0; gy < gh; ++gy)
        for (int gx = 0; gx < gw; ++gx) {
            int hist[256]{}, n = 0;
            for (int y = gy * B; y < std::min(p.h, (gy + 1) * B); y += 2)
                for (int x = gx * B; x < std::min(p.w, (gx + 1) * B); x += 2) { ++hist[luma(p.px[(size_t)y * p.w + x])]; ++n; }
            int v = 255, left = n / 10;
            while (v > 0 && (left -= hist[v]) >= 0) --v;
            bg[(size_t)gy * gw + gx] = v;
        }
    // Ô nằm trọn trong hình hoặc mảng chữ đậm: lấy nền từ các ô sáng hơn quanh đó.
    for (int pass = 0; pass < 3; ++pass) {
        std::vector<int> o = bg;
        for (int y = 0; y < gh; ++y)
            for (int x = 0; x < gw; ++x) {
                int m = 0;
                for (int j = std::max(0, y - 1); j <= std::min(gh - 1, y + 1); ++j)
                    for (int i = std::max(0, x - 1); i <= std::min(gw - 1, x + 1); ++i) m = std::max(m, o[(size_t)j * gw + i]);
                int& v = bg[(size_t)y * gw + x];
                if (v < m * 7 / 10) v = m;
            }
    }
    for (int y = 0; y < p.h; ++y) {
        double fy = std::clamp((y + .5) / B - .5, 0.0, gh - 1.0);
        int y0 = (int)fy, y1 = std::min(y0 + 1, gh - 1);
        for (int x = 0; x < p.w; ++x) {
            double fx = std::clamp((x + .5) / B - .5, 0.0, gw - 1.0);
            int x0 = (int)fx, x1 = std::min(x0 + 1, gw - 1);
            double u = fx - x0, v = fy - y0;
            double b = (bg[(size_t)y0 * gw + x0] * (1 - u) + bg[(size_t)y0 * gw + x1] * u) * (1 - v) + (bg[(size_t)y1 * gw + x0] * (1 - u) + bg[(size_t)y1 * gw + x1] * u) * v;
            uint32_t& c = p.px[(size_t)y * p.w + x];
            int k = (int)(256 * 255 / std::max(40.0, b));
            if (blackWhite) c = (luma(c) * k >> 8) < 165 ? 0xFF000000u : 0xFFFFFFFFu;
            else {
                // Kéo giãn 20..240 thành 0..255: nền thành trắng hẳn, chữ đậm hơn.
                auto s = [&](int sh) { return (uint32_t)std::clamp((((int)(c >> sh & 255) * k >> 8) - 20) * 255 / 220, 0, 255) << sh; };
                c = 0xFF000000u | s(0) | s(8) | s(16);
            }
        }
    }
}
