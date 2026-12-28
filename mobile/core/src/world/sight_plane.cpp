#include "sight_plane.hpp"
#include <algorithm>
#include <cmath>

namespace miles {
namespace world {

SightPlane::SightPlane(const RoadView& view, const Box& area, int columns, int rows)
    : cam_(view.cam), height_(view.pose.height), x0_(area.x0), y0_(area.y0),
      wide_(area.width() / static_cast<float>(std::max(1, columns))), tall_(area.height() / static_cast<float>(std::max(1, rows))),
      row_angle_(tall_ / view.cam.fy), column_angle_(wide_ / view.cam.fx) {
    // Yaw, then pitch, then roll, as in RoadView.
    const float cy = std::cos(view.pose.yaw), sy = std::sin(view.pose.yaw);
    const float cp = std::cos(view.pose.pitch + view.pitch_offset), sp = std::sin(view.pose.pitch + view.pitch_offset);
    const float cr = std::cos(view.pose.roll), sr = std::sin(view.pose.roll);
    const float turn[3][3] = {{cp * cy, cp * sy, sp},
                              {-cr * sy - sr * sp * cy, cr * cy - sr * sp * sy, sr * cp},
                              {-cr * sp * cy + sr * sy, -cr * sp * sy - sr * cy, cr * cp}};
    for (int i = 0; i < 3; ++i) std::copy(turn[i], turn[i] + 3, turn_[i]);
    for (int j = 0; j < 3; ++j) {
        const float k = j == 2 ? height_ : 1;             // a road point is (x, y, height below the lens)
        const float ahead = turn[0][j] * k, right = turn[1][j] * k, down = turn[2][j] * k;
        m_[0][j] = (cam_.fx * right + (cam_.cx - x0_) * ahead) / wide_ - 0.5f * ahead;
        m_[1][j] = (cam_.fy * down + (cam_.cy - y0_) * ahead) / tall_ - 0.5f * ahead;
        m_[2][j] = ahead;
    }
}

SightPlane::Ray SightPlane::pixel(float u, float v) const {
    const float c[3] = {1, (u - cam_.cx) / cam_.fx, (v - cam_.cy) / cam_.fy};
    float p[3] = {};
    for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) p[j] += turn_[i][j] * c[i];
    const float ahead = std::max(1e-3f, p[0]);
    return {p[1] / ahead, p[2] / ahead};
}

SightPlane::Ray SightPlane::ray(float column, float row) const {
    return pixel(x0_ + (column + 0.5f) * wide_, y0_ + (row + 0.5f) * tall_);
}

float SightPlane::told(const SceneLook& look, int column, int top, int low) const {
    if (look.range.size() != look.surface.size() || column < 0 || column >= look.columns || low >= look.rows) return 0;
    std::vector<float> all;
    const auto cell = [&](int r) { return static_cast<size_t>(r * look.columns + column); };
    for (int r = std::max(0, top); r <= low; ++r) {
        const float d = look.range[cell(r)] * cam_.fx;
        if (look.surface[cell(r)] == look.surface[cell(low)] && d > 0) all.push_back(d);
    }
    if (all.size() < 2) return 0;
    std::nth_element(all.begin(), all.begin() + static_cast<long>(all.size() / 2), all.end());
    const float middle = all[all.size() / 2];
    return middle > kToldFrom && middle < kToldTo ? middle : 0;
}

} // namespace world
} // namespace miles
