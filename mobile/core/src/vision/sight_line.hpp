#ifndef MILES_VISION_SIGHT_LINE_HPP
#define MILES_VISION_SIGHT_LINE_HPP

#include "miles/road.hpp"

namespace miles {

/// Direction in which a pixel looks, in road axes: metres to the right and
/// metres downwards per metre ahead. A point x metres ahead is at y = right * x,
/// and the road is seen there at down = camera height / x. Unlike pixels these
/// numbers do not depend on lens, mounting angles or picture size.
struct SightLine { float right = 0, down = 0; };

/// Converts between pixels and sight lines, matching RoadView but also valid
/// above the horizon.
class SightLines {
public:
    explicit SightLines(const RoadView& view);
    SightLine at(float u, float v) const;
    void      pixel(const SightLine& s, float& u, float& v) const;
    float     perPixel() const { return 1.0f / fx_; }

private:
    float fx_, fy_, cx_, cy_;
    float m_[3][3];                        ///< Camera axes (forward, right, down) to road axes
};

} // namespace miles

#endif
