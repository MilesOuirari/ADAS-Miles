#ifndef MILES_VISION_GROWTH_HPP
#define MILES_VISION_GROWTH_HPP

#include "miles/types.hpp"
#include <vector>

namespace miles {

/// A small picture of one road user, without colours.
struct Patch {
    Time  t = 0;
    Box   box;                             ///< Of the road user, pixels of the camera picture
    int   width = 0, height = 0;
    float step = 1;                        ///< Camera pixels per sample
    float x0 = 0, y0 = 0;                  ///< Camera pixel of the first sample
    /// Brightness, logarithmic like the eye sees it: lamps that go on and off would drown everything else.
    std::vector<uint8_t> light;
    bool empty() const { return light.empty(); }
};

/// Cuts out `box` and `margin` times its size on every side. No more than about `finest` samples across the box: a close
/// vehicle needs no better picture than a far one. Empty if the box is too small to tell anything.
Patch cutOut(const Image& image, const Box& box, float margin, int finest);

/// How well an earlier picture of a road user fits over the present one. Correlation, 1 = the same picture, 0 = cannot be told.
struct Growth {
    float same = 0;                        ///< if it is hardly larger now
    float claimed = 0;                     ///< if it is as much larger as claimed, or at least clearly larger
};

/**
 * What comes nearer grows. This lays the picture of `before` over `now`, larger or smaller and moved a little, and says which
 * growth fits: none, or the one that the measured closing speed claims (`times`, size now / size before, more than 1). No
 * network takes part: a box that jumps to a neighbour, or suddenly holds two vehicles, grows, but what is in it does not.
 */
Growth growth(const Patch& before, const Patch& now, float times);

} // namespace miles

#endif
