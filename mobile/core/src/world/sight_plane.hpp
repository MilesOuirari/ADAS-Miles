#ifndef MILES_WORLD_SIGHT_PLANE_HPP
#define MILES_WORLD_SIGHT_PLANE_HPP

#include "miles/road.hpp"
#include "miles/surroundings.hpp"
#include <cmath>

namespace miles {
namespace world {

/// Between the cells of a label field and the road, prepared for many points.
/// Cells are counted from their middle: column 0.0 is the middle of the first one.
class SightPlane {
public:
    SightPlane(const RoadView& view, const Box& area, int columns, int rows);

    /// Homogeneous cell of the road point (x, y): column = c / w, row = r / w. Linear in x and y.
    struct Cell { float c, r, w; };
    Cell at(float x, float y) const {
        return {m_[0][0] * x + m_[0][1] * y + m_[0][2], m_[1][0] * x + m_[1][1] * y + m_[1][2],
                m_[2][0] * x + m_[2][1] * y + m_[2][2]};
    }
    /// The same step by step along a line on the road.
    Cell step(float dx, float dy) const {
        return {m_[0][0] * dx + m_[0][1] * dy, m_[1][0] * dx + m_[1][1] * dy, m_[2][0] * dx + m_[2][1] * dy};
    }

    /// Line of sight through a cell, per metre ahead.
    struct Ray { float right, down; };
    Ray ray(float column, float row) const;
    Ray pixel(float u, float v) const;

    float height() const { return height_; }              ///< Of the lens [m]
    float rowAngle() const { return row_angle_; }         ///< Height of a row [rad]
    float columnAngle() const { return column_angle_; }

    /// What the network says about the distance of the cells in one column from row `top` to row `low` that show
    /// the same as the lowest one: their median, 0 = nothing. Rough, see kToldError [m].
    float told(const SceneLook& look, int column, int top, int low) const;

private:
    float m_[3][3];
    float turn_[3][3];                                    ///< Camera axes from road axes (ahead, right, down)
    Intrinsics cam_;
    float height_, x0_, y0_, wide_, tall_, row_angle_, column_angle_;
};

/// Distances that the network tells: one standard deviation, relative, and where they are of use at all [m].
constexpr float kToldError = 0.3f, kToldFrom = 12.0f, kToldTo = 50.0f;

/// Joins two measurements of the same distance; the first one becomes better.
inline void join(float& range, float& sigma, float other, float other_sigma) {
    const float k = sigma * sigma / (sigma * sigma + other_sigma * other_sigma);
    range += k * (other - range);
    sigma *= std::sqrt(1 - k);
}

} // namespace world
} // namespace miles

#endif
