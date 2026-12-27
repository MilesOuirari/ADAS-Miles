#ifndef ADAS_RENDER_RENDER_FRAME_HPP
#define ADAS_RENDER_RENDER_FRAME_HPP

#include "data/DataModels.hpp"

namespace adas::render {

enum class CameraMode : uint8 { CHASE, BIRDS_EYE, DRIVER, COUNT };

/// Everything needed to draw one image. All signals are already extrapolated
/// to the same display time, so the renderers can use them as they are.
struct RenderFrame {
    ScenarioConfig scenario;
    EgoState       ego;
    RoadGeometry   road;
    RoadFeatures   features;
    ObjectList     objects;
    Trajectory     trajectory;
    HudState       hud;

    float32    time      = 0.0f;   ///< Seconds since the scenario run started
    float32    dt        = 0.0f;   ///< Seconds since the previous image (0 on the first)
    boolean    new_run   = false;  ///< First image of a new run: snap all smoothing
    int        width     = 1280;   ///< Framebuffer pixels
    int        height    = 720;
    CameraMode camera    = CameraMode::CHASE;
    boolean    auto_cycle = true;
};

} // namespace adas::render

#endif // ADAS_RENDER_RENDER_FRAME_HPP
