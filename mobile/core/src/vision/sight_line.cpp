#include "sight_line.hpp"
#include <algorithm>
#include <cmath>

namespace miles {

SightLines::SightLines(const RoadView& v)
    : fx_(std::max(1.0f, v.cam.fx)), fy_(std::max(1.0f, v.cam.fy)), cx_(v.cam.cx), cy_(v.cam.cy) {
    const float cy = std::cos(v.pose.yaw), sy = std::sin(v.pose.yaw);
    const float cp = std::cos(v.pose.pitch + v.pitch_offset), sp = std::sin(v.pose.pitch + v.pitch_offset);
    const float cr = std::cos(v.pose.roll), sr = std::sin(v.pose.roll);
    // Undo roll, then pitch, then yaw.
    const float m[3][3] = {{cy * cp, -sy * cr - cy * sp * sr,  sy * sr - cy * sp * cr},
                           {sy * cp,  cy * cr - sy * sp * sr, -cy * sr - sy * sp * cr},
                           {sp,       cp * sr,                 cp * cr}};
    for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) m_[i][j] = m[i][j];
}

SightLine SightLines::at(float u, float v) const {
    const float a = (u - cx_) / fx_, b = (v - cy_) / fy_;
    const float ahead = std::max(0.05f, m_[0][0] + m_[0][1] * a + m_[0][2] * b);
    return {(m_[1][0] + m_[1][1] * a + m_[1][2] * b) / ahead, (m_[2][0] + m_[2][1] * a + m_[2][2] * b) / ahead};
}

void SightLines::pixel(const SightLine& s, float& u, float& v) const {
    const float c[3] = {m_[0][0] + m_[1][0] * s.right + m_[2][0] * s.down,
                        m_[0][1] + m_[1][1] * s.right + m_[2][1] * s.down,
                        m_[0][2] + m_[1][2] * s.right + m_[2][2] * s.down};
    const float ahead = std::max(0.05f, c[0]);
    u = cx_ + fx_ * c[1] / ahead;
    v = cy_ + fy_ * c[2] / ahead;
}

} // namespace miles
