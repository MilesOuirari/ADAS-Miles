#include "calibration_ground.hpp"
#include "lanes_marks.hpp"
#include <algorithm>
#include <cmath>

namespace miles {
namespace calib {
namespace {

constexpr float kMinWay = 1.5f, kMaxWay = 9.0f;        // m between two pictures
constexpr int   kPatch = 24;                           // cells, 1.2 m

struct Best { float score = -1; int row = 0, col = 0; };

} // namespace

void GroundFlow::sample(const Image& image, const CameraPose& pose, float pitch_offset, std::vector<float>& out) const {
    out.assign(static_cast<size_t>(kRows * kCols), -1.0f);
    const lanes::CameraAxes axes(pose, pitch_offset);
    const auto& m = axes.m;
    const Intrinsics& cam = image.cam;
    const int w = cam.width, h = cam.height;
    const uint8_t* gray = image.gray.data();
    for (int r = 0; r < kRows; ++r) {
        // Camera coordinates are linear in the road coordinates.
        const float x = kFrom + (static_cast<float>(r) + 0.5f) * kCell;
        float y = -kSide + 0.5f * kCell;
        float cx = m[0][0] * x + m[1][0] * y + m[2][0] * pose.height;
        float cy = m[0][1] * x + m[1][1] * y + m[2][1] * pose.height;
        float cz = m[0][2] * x + m[1][2] * y + m[2][2] * pose.height;
        const float dx = m[1][0] * kCell, dy = m[1][1] * kCell, dz = m[1][2] * kCell;
        float* line = out.data() + static_cast<size_t>(r) * kCols;
        for (int c = 0; c < kCols; ++c, cx += dx, cy += dy, cz += dz) {
            const float u = cam.cx + cam.fx * cy / cx, v = cam.cy + cam.fy * cz / cx;
            if (!(u >= 0 && v >= 0 && u < static_cast<float>(w - 1) && v < static_cast<float>(h - 1))) continue;
            const int iu = static_cast<int>(u), iv = static_cast<int>(v);
            const float fu = u - static_cast<float>(iu), fv = v - static_cast<float>(iv);
            const uint8_t* p = gray + static_cast<size_t>(iv) * static_cast<size_t>(w) + iu;
            line[c] = (static_cast<float>(p[0]) * (1 - fu) + static_cast<float>(p[1]) * fu) * (1 - fv) +
                      (static_cast<float>(p[w]) * (1 - fu) + static_cast<float>(p[w + 1]) * fu) * fv;
        }
    }
}

bool GroundFlow::update(const Image& image, const CameraPose& pose, float pitch_offset, float ahead, float turn,
                        float doubt, std::vector<GroundShift>& shifts) {
    shifts.clear();
    ahead_ += ahead;
    turn_ += turn;
    const bool same = have_ && std::fabs(pose.pitch - pose_.pitch) < 1e-5f && std::fabs(pose.yaw - pose_.yaw) < 1e-5f &&
                      std::fabs(pose.roll - pose_.roll) < 1e-5f && std::fabs(pose.height - pose_.height) < 1e-4f;
    if (same && ahead_ < kMinWay) return false;
    sample(image, pose, pitch_offset, now_);
    const bool compare = same && ahead_ < kMaxWay;
    if (compare) {
        const float way = ahead_;
        const int   base = static_cast<int>(std::lround(way / kCell));
        const int   reach_r = static_cast<int>((doubt * way + 0.15f) / kCell), reach_c = 6;
        const auto correlate = [&](int r0, int c0, int r1, int c1, int step) {
            // Normalised correlation; -1 where the picture ends.
            float sa = 0, sb = 0, saa = 0, sbb = 0, sab = 0, lowest = 1;
            for (int r = 0; r < kPatch; r += step) {
                const float* a = now_.data() + static_cast<size_t>((r0 + r) * kCols + c0);
                const float* b = before_.data() + static_cast<size_t>((r1 + r) * kCols + c1);
                for (int c = 0; c < kPatch; c += step) {
                    sa += a[c]; sb += b[c]; saa += a[c] * a[c]; sbb += b[c] * b[c]; sab += a[c] * b[c];
                    lowest = std::min(lowest, std::min(a[c], b[c]));
                }
            }
            if (lowest < 0) return -1.0f;
            const float n = static_cast<float>((kPatch / step) * (kPatch / step));
            const float va = saa - sa * sa / n, vb = sbb - sb * sb / n;
            if (va < 2 * n || vb < 2 * n) return -1.0f;
            return (sab - sa * sb / n) / std::sqrt(va * vb);
        };
        for (int r0 = 0; r0 + kPatch < kRows; r0 += 20) for (int c0 = 0; c0 + kPatch <= kCols; c0 += kPatch) {
            if (r0 + base + kPatch >= kRows) continue;
            // The turn of the car moves the patch sideways: rotate its middle back.
            const float x = kFrom + (static_cast<float>(r0) + kPatch / 2.0f) * kCell;
            const float y = -kSide + (static_cast<float>(c0) + kPatch / 2.0f) * kCell;
            const float side = turn_ * (x + 0.5f * way);
            const int   shift_c = static_cast<int>(std::lround(side / kCell));
            Best best;
            const auto look = [&](int r1, int c1, int step) {
                if (r1 < 0 || c1 < 0 || r1 + kPatch > kRows || c1 + kPatch > kCols) return -1.0f;
                const float s = correlate(r0, c0, r1, c1, step);
                if (s > best.score) best = {s, r1, c1};
                return s;
            };
            for (int i = -reach_r; i <= reach_r; i += 2) for (int j = -reach_c; j <= reach_c; j += 2) look(r0 + base + i, c0 + shift_c + j, 2);
            if (best.score < 0.6f) continue;
            const Best rough = best;
            best = Best();
            for (int i = -2; i <= 2; ++i) for (int j = -2; j <= 2; ++j) look(rough.row + i, rough.col + j, 1);
            if (best.score < 0.75f) continue;
            const Best top = best;
            // Best at the end of the range: the real place lies beyond it. Better where it was before: this goes along with the car,
            // like the edge of its own light or a reflection of the bonnet, and is no road.
            if (std::abs(top.row - r0 - base) >= reach_r || std::abs(top.col - c0 - shift_c) >= reach_c) continue;
            if (correlate(r0, c0, r0, c0, 1) > top.score) continue;
            const float up = look(top.row - 1, top.col, 1), down = look(top.row + 1, top.col, 1);
            const float left = look(top.row, top.col - 1, 1), right = look(top.row, top.col + 1, 1);
            const float curve_r = up - 2 * top.score + down, curve_c = left - 2 * top.score + right;
            if (up < 0 || down < 0 || left < 0 || right < 0 || curve_r > -0.004f) continue;
            GroundShift g;
            g.x = x; g.y = y; g.way = way;
            const float sub_r = 0.5f * (up - down) / curve_r, sub_c = curve_c < -1e-4f ? 0.5f * (left - right) / curve_c : 0.0f;
            g.dx = (static_cast<float>(top.row - r0) + sub_r) * kCell - way;
            g.dy = (static_cast<float>(top.col - c0) + sub_c) * kCell - side;
            g.match = top.score;
            g.sharp_x = -curve_r;
            g.sharp_y = -curve_c;
            shifts.push_back(g);
        }
    }
    before_.swap(now_);
    pose_ = pose;
    have_ = true;
    ahead_ = turn_ = 0;
    return compare;
}

} // namespace calib
} // namespace miles
