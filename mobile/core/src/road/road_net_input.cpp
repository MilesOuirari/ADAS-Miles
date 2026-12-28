#include "road_net_input.hpp"
#include <algorithm>
#include <array>
#include <cmath>

namespace miles {
namespace road_net {
namespace {

constexpr double kApart = 0.2, kLeast = 0.12, kMost = 0.32;    // seconds between the two pictures: wanted, allowed
constexpr double kClose = 0.03;                                // pictures closer together are not kept

using Matrix = std::array<float, 9>;

Matrix times(const Matrix& a, const Matrix& b) {
    Matrix c{};
    for (size_t i = 0; i < 3; ++i)
        for (size_t j = 0; j < 3; ++j)
            for (size_t k = 0; k < 3; ++k) c[3 * i + j] += a[3 * i + k] * b[3 * k + j];
    return c;
}

/// Pixel of the view -> pixel of the upright picture. Same turn as RoadView: yaw, then pitch, then roll.
Matrix viewToPicture(const Intrinsics& cam, const CameraPose& pose, const View& view) {
    const float cy = std::cos(pose.yaw), sy = std::sin(pose.yaw), cp = std::cos(pose.pitch), sp = std::sin(pose.pitch),
                cr = std::cos(pose.roll), sr = std::sin(pose.roll);
    // axes: right, down, forward
    const Matrix unproject{1 / view.focal, 0, -view.cx / view.focal, 0, 1 / view.focal, -view.cy / view.focal, 0, 0, 1};
    const Matrix yaw{cy, 0, -sy, 0, 1, 0, sy, 0, cy}, pitch{1, 0, 0, 0, cp, -sp, 0, sp, cp}, roll{cr, sr, 0, -sr, cr, 0, 0, 0, 1};
    const Matrix project{cam.fx, 0, cam.cx, 0, cam.fy, cam.cy, 0, 0, 1};
    return times(project, times(roll, times(pitch, times(yaw, unproject))));
}

/// Pixel of the upright picture -> pixel of the buffer.
Matrix pictureToBuffer(const Picture& p) {
    const float w = static_cast<float>(p.width - 1), h = static_cast<float>(p.height - 1);
    switch (p.rotation) {
        case 90:  return {0, 1, 0, -1, 0, h, 0, 0, 1};
        case 180: return {-1, 0, w, 0, -1, h, 0, 0, 1};
        case 270: return {0, -1, w, 1, 0, 0, 0, 0, 1};
        default:  return {1, 0, 0, 0, 1, 0, 0, 0, 1};
    }
}

struct Plane {
    const uint8_t* data;
    int width, height, stride, step;
    /// Between four pixels, in 1/32 of a pixel. Outside of the picture its edge is repeated.
    uint8_t at(float x, float y) const {
        const int fx = static_cast<int>(std::lround(std::min(std::max(x, 0.0f), static_cast<float>(width - 1)) * 32));
        const int fy = static_cast<int>(std::lround(std::min(std::max(y, 0.0f), static_cast<float>(height - 1)) * 32));
        const int x0 = fx >> 5, y0 = fy >> 5, x1 = std::min(x0 + 1, width - 1), y1 = std::min(y0 + 1, height - 1);
        const int ax = fx & 31, ay = fy & 31;
        const uint8_t* a = data + static_cast<ptrdiff_t>(y0) * stride;
        const uint8_t* b = data + static_cast<ptrdiff_t>(y1) * stride;
        const int v = (32 - ay) * ((32 - ax) * a[x0 * step] + ax * a[x1 * step]) + ay * ((32 - ax) * b[x0 * step] + ax * b[x1 * step]);
        return static_cast<uint8_t>((v + 512) >> 10);
    }
};

/// Buffer pixel for a pixel of the view. Behind the camera there is nothing: far outside.
void place(const Matrix& m, float u, float v, float& x, float& y) {
    const float w = m[6] * u + m[7] * v + m[8];
    if (w < 1e-3f) { x = y = -1; return; }
    x = (m[0] * u + m[1] * v + m[2]) / w;
    y = (m[3] * u + m[4] * v + m[5]) / w;
}

bool sample(const Picture& p, const CameraPose& pose, const View& view, std::vector<uint8_t>& out) {
    const Matrix m = times(pictureToBuffer(p), viewToPicture(p.cam, pose, view));
    for (float value : m) if (!std::isfinite(value)) return false;
    const Plane gray{p.y, p.width, p.height, p.y_stride, 1};
    const Plane us{p.u, p.width / 2, p.height / 2, p.uv_stride, p.uv_step}, vs{p.v, p.width / 2, p.height / 2, p.uv_stride, p.uv_step};
    out.resize(kCells * kPlanes);
    uint8_t* cell = out.data();
    for (int row = 0; row < kRows; ++row) {
        for (int column = 0; column < kColumns; ++column, cell += kPlanes) {
            const float u = static_cast<float>(2 * column), v = static_cast<float>(2 * row);
            float x, y;
            for (int k = 0; k < 4; ++k) {          // first down, then right
                place(m, u + static_cast<float>(k / 2), v + static_cast<float>(k % 2), x, y);
                cell[k] = gray.at(x, y);
            }
            place(m, u + 0.5f, v + 0.5f, x, y);    // colours have half the size, their pixels lie between four gray ones
            cell[4] = us.at((x - 0.5f) / 2, (y - 0.5f) / 2);
            cell[5] = vs.at((x - 0.5f) / 2, (y - 0.5f) / 2);
        }
    }
    return true;
}

bool makesSense(const Picture& p) {
    if (!p.y || !p.u || !p.v || p.width < 16 || p.height < 16 || p.width > 8192 || p.height > 8192) return false;
    if (p.y_stride < p.width || p.uv_step < 1 || p.uv_stride < (p.width / 2 - 1) * p.uv_step + 1) return false;
    if (p.rotation != 0 && p.rotation != 90 && p.rotation != 180 && p.rotation != 270) return false;
    const bool turned = p.rotation == 90 || p.rotation == 270;
    return p.cam.width == (turned ? p.height : p.width) && p.cam.height == (turned ? p.width : p.height) && p.cam.fx > 1 && p.cam.fy > 1;
}

} // namespace

bool look(const Picture& picture, const CameraPose& pose, Seen& out) {
    out.t = picture.t;
    return makesSense(picture) && sample(picture, pose, kNear, out.near) && sample(picture, pose, kWide, out.wide);
}

const Seen* Memory::add(Seen&& now) {
    if (!seen_.empty() && now.t <= seen_.back().t) seen_.clear();          // the clock went back: a new drive
    while (!seen_.empty() && now.t - seen_.front().t > kMost) seen_.pop_front();
    if (seen_.size() > 1 && now.t - seen_[seen_.size() - 2].t < kClose) seen_.pop_back();
    seen_.push_back(std::move(now));
    const Seen* best = nullptr;
    for (const Seen& s : seen_) {
        const double apart = seen_.back().t - s.t;
        if (apart < kLeast || apart > kMost) continue;
        if (!best || std::fabs(apart - kApart) < std::fabs(seen_.back().t - best->t - kApart)) best = &s;
    }
    return best;
}

void fill(const std::vector<uint8_t>& older, const std::vector<uint8_t>& newer, float* input) {
    for (size_t cell = 0; cell < kCells; ++cell) {
        for (size_t k = 0; k < kPlanes; ++k) *input++ = older[cell * kPlanes + k];
        for (size_t k = 0; k < kPlanes; ++k) *input++ = newer[cell * kPlanes + k];
    }
}

} // namespace road_net
} // namespace miles
