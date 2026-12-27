#include "miles/picture.hpp"
#include <algorithm>

namespace miles {
namespace {
inline uint8_t clamp8(int v) { return static_cast<uint8_t>(std::min(std::max(v, 0), 255)); }
} // namespace

bool convert(const Picture& in, int max_side, Image& out, bool colour) {
    const int w = in.width, h = in.height;
    if (!in.y || !in.u || !in.v || w < 16 || h < 16 || w > 8192 || h > 8192 || max_side < 16) return false;
    if (in.y_stride < w || in.uv_step < 1 || in.uv_stride < ((w + 1) / 2 - 1) * in.uv_step + 1) return false;
    if (in.rotation != 0 && in.rotation != 90 && in.rotation != 180 && in.rotation != 270) return false;

    const bool turned = in.rotation == 90 || in.rotation == 270;
    const int  up_w = turned ? h : w, up_h = turned ? w : h;
    if (in.cam.width != up_w || in.cam.height != up_h) return false;

    const int step = std::max(1, (std::max(w, h) + max_side - 1) / max_side);
    const int ow = up_w / step, oh = up_h / step;
    if (ow < 8 || oh < 8) return false;
    out.t = in.t;
    out.cam = in.cam;
    out.cam.width = ow;
    out.cam.height = oh;
    const float s = 1.0f / static_cast<float>(step);
    out.cam.fx *= s;
    out.cam.fy *= s;
    out.cam.cx = (in.cam.cx + 0.5f) * s - 0.5f;
    out.cam.cy = (in.cam.cy + 0.5f) * s - 0.5f;
    out.rgb.resize(colour ? static_cast<size_t>(ow) * static_cast<size_t>(oh) * 3 : 0);
    out.gray.resize(static_cast<size_t>(ow) * static_cast<size_t>(oh));

    // One output pixel to the right or down is this step in the buffer.
    int right_x = step, right_y = 0, down_x = 0, down_y = step, first_x = 0, first_y = 0;
    switch (in.rotation) {
        case 90:  right_x = 0; right_y = -step; down_x = step; down_y = 0; first_y = h - step; break;
        case 180: right_x = -step; down_y = -step; first_x = w - step; first_y = h - step; break;
        case 270: right_x = 0; right_y = step; down_x = -step; down_y = 0; first_x = w - step; break;
        default: break;
    }
    // Picking the bytes first leaves plain arithmetic, which the compiler does for many pixels at once.
    std::vector<uint8_t> chroma(static_cast<size_t>(ow) * 2);
    uint8_t* const us = chroma.data();
    uint8_t* const vs = us + ow;
    const int area = step * step, middle = step / 2;
    for (int oy = 0; oy < oh; ++oy) {
        uint8_t* const gray = out.gray.data() + static_cast<size_t>(oy) * static_cast<size_t>(ow);
        // Top left buffer pixel of the block that becomes the first pixel of this row.
        const int x0 = first_x + oy * down_x, y0 = first_y + oy * down_y;
        const uint8_t* from = in.y + static_cast<ptrdiff_t>(y0) * in.y_stride + x0;
        const ptrdiff_t next = static_cast<ptrdiff_t>(right_y) * in.y_stride + right_x;
        if (step == 1) {
            if (next == 1) std::copy(from, from + ow, gray);
            else for (int ox = 0; ox < ow; ++ox, from += next) gray[ox] = *from;
        } else {
            for (int ox = 0; ox < ow; ++ox, from += next) {
                int sum = 0;
                for (int k = 0; k < step; ++k)
                    for (int i = 0; i < step; ++i) sum += from[static_cast<ptrdiff_t>(k) * in.y_stride + i];
                gray[ox] = static_cast<uint8_t>(area == 4 ? (sum + 2) >> 2 : (sum + area / 2) / area);
            }
        }
        if (!colour) continue;
        for (int ox = 0, x = x0 + middle, y = y0 + middle; ox < ow; ++ox, x += right_x, y += right_y) {
            const ptrdiff_t c = static_cast<ptrdiff_t>(y / 2) * in.uv_stride + static_cast<ptrdiff_t>(x / 2) * in.uv_step;
            us[ox] = in.u[c];
            vs[ox] = in.v[c];
        }
        uint8_t* const rgb = out.rgb.data() + static_cast<size_t>(oy) * static_cast<size_t>(ow) * 3;
        for (int ox = 0; ox < ow; ++ox) {
            const int y = gray[ox], u = us[ox] - 128, v = vs[ox] - 128;
            rgb[3 * ox]     = clamp8(y + ((359 * v + 128) >> 8));
            rgb[3 * ox + 1] = clamp8(y - ((88 * u + 183 * v + 128) >> 8));
            rgb[3 * ox + 2] = clamp8(y + ((454 * u + 128) >> 8));
        }
    }
    return true;
}

} // namespace miles
