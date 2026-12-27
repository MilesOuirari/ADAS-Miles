#include "miles/picture.hpp"
#include <algorithm>

namespace miles {
namespace {
inline uint8_t clamp8(int v) { return static_cast<uint8_t>(v < 0 ? 0 : v > 255 ? 255 : v); }
} // namespace

bool convert(const Picture& in, int max_side, Image& out) {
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
    out.rgb.resize(static_cast<size_t>(ow) * static_cast<size_t>(oh) * 3);
    out.gray.resize(static_cast<size_t>(ow) * static_cast<size_t>(oh));

    const int area = step * step;
    for (int oy = 0; oy < oh; ++oy) {
        uint8_t* rgb  = out.rgb.data() + static_cast<size_t>(oy) * static_cast<size_t>(ow) * 3;
        uint8_t* gray = out.gray.data() + static_cast<size_t>(oy) * static_cast<size_t>(ow);
        for (int ox = 0; ox < ow; ++ox) {
            // Top left buffer pixel of the block that becomes this output pixel.
            const int ux = ox * step, uy = oy * step;
            int bx = ux, by = uy;
            switch (in.rotation) {
                case 90:  bx = uy;                 by = h - step - ux; break;
                case 180: bx = w - step - ux;      by = h - step - uy; break;
                case 270: bx = w - step - uy;      by = ux;            break;
                default: break;
            }
            int sum = 0;
            for (int j = 0; j < step; ++j) {
                const uint8_t* row = in.y + static_cast<ptrdiff_t>(by + j) * in.y_stride + bx;
                for (int i = 0; i < step; ++i) sum += row[i];
            }
            const int y  = (sum + area / 2) / area;
            const int cx = (bx + step / 2) / 2, cy = (by + step / 2) / 2;
            const ptrdiff_t c = static_cast<ptrdiff_t>(cy) * in.uv_stride + static_cast<ptrdiff_t>(cx) * in.uv_step;
            const int u = in.u[c] - 128, v = in.v[c] - 128;
            gray[ox] = static_cast<uint8_t>(y);
            rgb[3 * ox]     = clamp8(y + ((359 * v + 128) >> 8));
            rgb[3 * ox + 1] = clamp8(y - ((88 * u + 183 * v + 128) >> 8));
            rgb[3 * ox + 2] = clamp8(y + ((454 * u + 128) >> 8));
        }
    }
    return true;
}

} // namespace miles
