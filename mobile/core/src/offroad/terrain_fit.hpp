#ifndef MILES_OFFROAD_TERRAIN_FIT_HPP
#define MILES_OFFROAD_TERRAIN_FIT_HPP

/// @file terrain_fit.hpp
/// @brief Gives the relative depth of the network its size and bends it to the points of SLAM. Used by TerrainMap. Work package 3.

#include "miles/terrain.hpp"
#include <vector>

namespace miles::offroad {

/// Distances of one look in metres, same grid as GroundLook::depth. 0 = not usable (edge, sky, no depth).
struct FittedDepth {
    std::vector<float> ahead;                       ///< Along the axis of the camera [m]
    float a = 0, b = 0;                             ///< 1 / distance = a * depth + b
    float rest = kInf;                              ///< Robust relative error before bending
    int   points = 0;                               ///< Known points that were used
};

struct V3 { double x = 0, y = 0, z = 0; };

/// `down`: unit vector from the lens square to the plane on which the car stands, level axes; null = the down axis of the phone.
/// False: fewer than 15 sure points, or rest > 0.25. Every look stands for itself: keeping 80 % of the scale of the look before, as
/// first planned, made the heights worse (the error of one look was handed on to the next ones).
bool fitDepth(const GroundLook& look, const SlamView& view, FittedDepth& out, const V3* down = nullptr);

} // namespace miles::offroad

#endif
