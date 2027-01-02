#ifndef MILES_OFFROAD_TERRAIN_FIT_HPP
#define MILES_OFFROAD_TERRAIN_FIT_HPP

/// @file terrain_fit.hpp
/// @brief Gives the relative depth of the network its size and bends it to the points of SLAM. Used by TerrainMap. Work package 3.

#include "miles/terrain.hpp"
#include <array>
#include <vector>

namespace miles::offroad {

/// Distances of one look in metres, same grid as GroundLook::depth. 0 = not usable (edge, sky, no depth).
struct FittedDepth {
    std::vector<float> ahead;                       ///< Along the axis of the camera [m]
    float a = 0, b = 0;                             ///< 1 / distance = a * depth + b
    float rest = kInf;                              ///< Robust relative error before bending
    int   points = 0;                               ///< Known points that were used
};

/// `last`: a and b of the look before or zeros; the new ones are smoothed with them. False: fewer than 15 usable points, or rest > 0.25.
bool fitDepth(const GroundLook& look, const SlamView& view, const std::array<float, 2>& last, FittedDepth& out);

} // namespace miles::offroad

#endif
