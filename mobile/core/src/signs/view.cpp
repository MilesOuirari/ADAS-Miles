#include "view.hpp"
#include <algorithm>
#include <cmath>

namespace miles {

void cutView(const Image& image, float x0, float y0, float step, int width, int height, float* out) {
    const int w = image.width(), h = image.height();
    const int points = std::clamp(static_cast<int>(std::ceil(step - 0.25f)), 1, 16);
    const float fine = step / static_cast<float>(points), share = 1.0f / static_cast<float>(points * points);
    const uint8_t* rgb = image.rgb.data();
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
            for (int c = 0; c < 3; ++c) *out++ = sum[c] * share;
        }
    }
}

void copyPart(const Image& image, int x0, int y0, int reduce, int width, int height, float* out, int line) {
    const size_t across = 3 * static_cast<size_t>(image.width());
    const float  share = 1.0f / static_cast<float>(reduce * reduce);
    for (int j = 0; j < height; ++j) {
        const uint8_t* p = image.rgb.data() + static_cast<size_t>(y0 + j * reduce) * across + 3 * x0;
        float*         o = out + 3 * static_cast<size_t>(j) * static_cast<size_t>(line);
        if (reduce == 1) {
            std::copy(p, p + 3 * width, o);
            continue;
        }
        for (int i = 0; i < width; ++i, p += 3 * reduce, o += 3) {
            int sum[3] = {0, 0, 0};
            for (int y = 0; y < reduce; ++y)
                for (int x = 0; x < reduce; ++x) for (int c = 0; c < 3; ++c) sum[c] += p[static_cast<size_t>(y) * across + static_cast<size_t>(3 * x + c)];
            for (int c = 0; c < 3; ++c) o[c] = static_cast<float>(sum[c]) * share;
        }
    }
}

} // namespace miles
