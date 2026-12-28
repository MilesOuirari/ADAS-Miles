#ifndef MILES_OVERLAY_HPP
#define MILES_OVERLAY_HPP

/**
 * @file overlay.hpp
 * @brief What the camera view draws over the newest picture: solid boxes, traffic lights, edges of the road.
 */

#include "miles/surroundings.hpp"
#include "miles/types.hpp"
#include <vector>

namespace miles {

/// Places are shares of the picture's width and height, also beyond 0..1.
struct Overlay {
    struct Spot { float u = 0, v = 0; };
    /// A road user as a box on the road.
    struct Body {
        bool solid = false;                   ///< False = only the flat box is known
        bool sure  = false;                   ///< Of the direction it faces
        Spot corners[8];                      ///< On the road: behind left, behind right, front right, front left as it faces; then the same above
        Spot arrow[2];                        ///< On the road, from its front on
    };
    struct Light {
        Box         box;                      ///< Housing
        LightColour colour = LightColour::UNKNOWN;
        bool        ours   = false;
        bool        sure   = false;
    };
    struct Edge {
        Spot  at;
        float sure = 0;                       ///< 0..1
        bool  open = false;                   ///< No edge between this point and the next: a side road
    };
    std::vector<Body>  bodies;                ///< One for every road user of the state, in the same order
    std::vector<Light> lights;                ///< Nearest first
    std::vector<Edge>  left, right;           ///< From near to far
};

/// Empty if the state does not belong to a picture, as in the demo and in recorded trips.
Overlay overlay(const LiveState& s);

} // namespace miles

#endif
