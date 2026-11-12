#include "convert.h"

#include <algorithm>

namespace celv2 {

std::string Y4mHeader(int w, int h, int rate, int scale) {
    return "YUV4MPEG2 W" + std::to_string(w) + " H" + std::to_string(h) + " F" + std::to_string(rate) + ":" +
           std::to_string(scale) + " Ip A1:1 C420p10\n";
}

namespace {
constexpr float kKr = 0.2126f, kKb = 0.0722f, kKg = 1.0f - kKr - kKb;
constexpr float kIn = 1.0f / 65535.0f;

uint16_t To10(float v) { return uint16_t(std::clamp(int(v + 0.5f), 0, 1023)); }
float Luma(float r, float g, float b) { return kKr * r + kKg * g + kKb * b; }
}  // namespace

void Pa64ToI010(const uint16_t* pa64, int w, int h, uint16_t* out) {
    uint16_t* py = out;
    uint16_t* pu = out + size_t(w) * h;
    uint16_t* pv = pu + size_t(w / 2) * (h / 2);
    for (int y = 0; y < h; y += 2) {
        const uint16_t* row0 = pa64 + size_t(y) * w * 4;
        const uint16_t* row1 = row0 + size_t(w) * 4;
        for (int x = 0; x < w; x += 2) {
            const uint16_t* p[4] = { row0 + x * 4, row0 + x * 4 + 4, row1 + x * 4, row1 + x * 4 + 4 };
            float sr = 0, sg = 0, sb = 0;
            for (int i = 0; i < 4; i++) {
                float r = p[i][0] * kIn, g = p[i][1] * kIn, b = p[i][2] * kIn;
                py[size_t(y + i / 2) * w + x + i % 2] = To10(64.0f + 876.0f * Luma(r, g, b));
                sr += r; sg += g; sb += b;
            }
            sr *= 0.25f; sg *= 0.25f; sb *= 0.25f;
            float yl = Luma(sr, sg, sb);
            size_t c = size_t(y / 2) * (w / 2) + x / 2;
            pu[c] = To10(512.0f + 896.0f * (sb - yl) / (2.0f * (1.0f - kKb)));
            pv[c] = To10(512.0f + 896.0f * (sr - yl) / (2.0f * (1.0f - kKr)));
        }
    }
}

}  // namespace celv2
