// Tiến trình nhận dạng chữ, tách riêng khỏi phần mềm chính để nhẹ và an toàn.
// Tham số: <thư mục dữ liệu> <ngôn ngữ>. Vào qua stdin, lặp lại: 3 số int32 (rộng, cao, dpi) rồi rộng*cao byte xám.
// Ra qua stdout, mỗi từ một dòng: L x0 y0 x1 y1 b0 b1 (dòng chữ) hoặc W x0 y0 x1 y1 tin-cậy<TAB>chữ; hết trang: END.
#include <fcntl.h>
#include <io.h>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <vector>
#include <tesseract/baseapi.h>
#include <tesseract/resultiterator.h>

int main(int argc, char** argv) {
    if (argc < 3) return 2;
    _setmode(0, _O_BINARY);
    _setmode(1, _O_BINARY);
    tesseract::TessBaseAPI api;
    if (api.Init(argv[1], argv[2], tesseract::OEM_LSTM_ONLY)) return 3;
    api.SetVariable("debug_file", "NUL");
    api.SetPageSegMode(tesseract::PSM_AUTO);
    printf("READY\n");
    fflush(stdout);
    int32_t h[3];
    std::vector<uint8_t> px;
    while (fread(h, 4, 3, stdin) == 3) {
        if (h[0] < 1 || h[1] < 1 || h[0] > 20000 || h[1] > 20000) return 4;
        px.resize((size_t)h[0] * h[1]);
        if (fread(px.data(), 1, px.size(), stdin) != px.size()) return 5;
        api.SetImage(px.data(), h[0], h[1], 1, h[0]);
        api.SetSourceResolution(h[2]);
        if (!api.Recognize(nullptr)) {
            std::unique_ptr<tesseract::ResultIterator> it(api.GetIterator());
            if (it) do {
                int a, b, c, d;
                if (it->IsAtBeginningOf(tesseract::RIL_TEXTLINE) && it->BoundingBox(tesseract::RIL_TEXTLINE, &a, &b, &c, &d)) {
                    int u = a, v = d, w = c, z = d;
                    it->Baseline(tesseract::RIL_TEXTLINE, &u, &v, &w, &z);
                    // Đưa hai đầu đường chân chữ về mép trái và phải của dòng.
                    double k = w != u ? double(z - v) / (w - u) : 0;
                    printf("L %d %d %d %d %d %d\n", a, b, c, d, int(v + k * (a - u)), int(v + k * (c - u)));
                }
                std::unique_ptr<char[]> t(it->GetUTF8Text(tesseract::RIL_WORD));
                if (t && *t.get() && it->BoundingBox(tesseract::RIL_WORD, &a, &b, &c, &d))
                    printf("W %d %d %d %d %d\t%s\n", a, b, c, d, int(it->Confidence(tesseract::RIL_WORD)), t.get());
            } while (it->Next(tesseract::RIL_WORD));
        }
        api.Clear();
        printf("END\n");
        fflush(stdout);
    }
    return 0;
}
