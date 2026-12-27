#ifndef ADAS_WORLD_ROAD_MODEL_HPP
#define ADAS_WORLD_ROAD_MODEL_HPP

/**
 * @file RoadModel.hpp
 * @brief Generates an endless road centreline and keeps the window around the ego.
 *
 * Curvature is a smooth function of s (two superimposed sine waves), heading
 * and position are its running integrals. The start is always straight.
 */

#include "data/DataModels.hpp"

namespace adas {

class RoadModel {
public:
    static constexpr float32 kBehind = 120.0f;   ///< Window behind the ego [m]

    RoadModel() { reset(0.0f, 0); }

    /// Start a new road at s = 0. intensity as in ScenarioConfig::curve_intensity.
    void reset(float32 curve_intensity, uint32 seed);

    /// Move the window so that it starts kBehind metres behind ego_s.
    void update(float32 ego_s);

    float32 curvatureAt(float32 s) const;
    const RoadGeometry& geometry() const { return window_; }

private:
    void append();

    RoadGeometry window_;
    float32 peak_curvature_ = 0.0f;
    float32 phase_          = 0.0f;
};

} // namespace adas

#endif // ADAS_WORLD_ROAD_MODEL_HPP
