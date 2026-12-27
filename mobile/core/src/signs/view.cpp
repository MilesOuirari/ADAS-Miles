#include "view.hpp"
#include <algorithm>
#include <cmath>

namespace miles {

void cutView(const Image& image, float x0, float y0, float step, int width, int height, float* out) {
    const int w = image.width(), h = image.height();
    const int points = std::clamp(static_cast<int>(std::ceil(step - 0.25f)), 1, 16);
    const float fine = step / static_cast<float>(points), share = 1.0f / static_cast<float>(points * points);
    const uint8_t* rgb = image.rgb.data();
    float* plane[3] = {out, out + width * height, out + 2 * width * height};
    for (int j = 0; j < height; ++j) {
        for (int i = 0; i < width; ++i) {
            float sum[3] = {0, 0, 0};
            for (int q = 0; q < points; ++q) {
                const float v = std::clamp(y0 + (static_cast<float>(j * points + q) + 0.5f) * fine, 0.0f, static_cast<float>(h - 1));
                const int   iv = std::min(static_cast<int>(v), h - 2);
                const float fv = v - static_cast<float>(iv);
                for (int p = 0; p < points; ++p) {
                    const float u = std::clamp(x0 + (static_cast<float>(i * points + p) + 0.5f) * fine, 0.0f, static_cast<float>(w - 1));
                    const int   iu = std::min(static_cast<int>(u), w - 2);
                    const float fu = u - static_cast<float>(iu);
                    const uint8_t* a = rgb + 3 * (static_cast<size_t>(iv) * static_cast<size_t>(w) + static_cast<size_t>(iu));
                    const uint8_t* b = a + 3 * static_cast<size_t>(w);
                    for (int c = 0; c < 3; ++c) {
                        const float top = static_cast<float>(a[c]) + fu * static_cast<float>(a[c + 3] - a[c]);
                        const float low = static_cast<float>(b[c]) + fu * static_cast<float>(b[c + 3] - b[c]);
                        sum[c] += top + fv * (low - top);
                    }
                }
            }
            for (int c = 0; c < 3; ++c) *plane[c]++ = sum[c] * share;
        }
    }
}

void copyRows(const Image& image, int first_row, int reduce, int width, int height, float* out) {
    const size_t line = 3 * static_cast<size_t>(image.width());
    float* r = out;
    float* g = out + width * height;
    float* b = g + width * height;
    for (int j = 0; j < height; ++j, r += width, g += width, b += width) {
        const uint8_t* p = image.rgb.data() + static_cast<size_t>(first_row + j * reduce) * line;
        if (reduce == 1) {
            for (int i = 0; i < width; ++i) {
                r[i] = p[3 * i];
                g[i] = p[3 * i + 1];
                b[i] = p[3 * i + 2];
            }
            continue;
        }
        const float share = 1.0f / static_cast<float>(reduce * reduce);
        for (int i = 0; i < width; ++i) {
            int sum[3] = {0, 0, 0};
            for (int y = 0; y < reduce; ++y) {
                const uint8_t* q = p + static_cast<size_t>(y) * line + 3 * i * reduce;
                for (int x = 0; x < reduce; ++x, q += 3) for (int c = 0; c < 3; ++c) sum[c] += q[c];
            }
            r[i] = static_cast<float>(sum[0]) * share;
            g[i] = static_cast<float>(sum[1]) * share;
            b[i] = static_cast<float>(sum[2]) * share;
        }
    }
}

} // namespace miles
