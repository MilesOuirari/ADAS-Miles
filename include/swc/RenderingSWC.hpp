#ifndef ADAS_SWC_RENDERING_SWC_HPP
#define ADAS_SWC_RENDERING_SWC_HPP

/**
 * @file RenderingSWC.hpp
 * @brief Collects all published signals into a RenderFrame and draws it.
 *
 * Unlike the other components this one runs at display rate. The simulation
 * advances in fixed steps, so between two steps everything that moves is
 * extrapolated by the time left over — otherwise motion judders.
 */

#include "core/ComponentBase.hpp"
#include "core/Port.hpp"
#include "data/DataModels.hpp"
#include "render/RenderFrame.hpp"
#include <memory>

struct GLFWwindow;

namespace adas {

namespace render { class WorldRenderer; class HudRenderer; }

class RenderingSWC : public ComponentBase {
public:
    explicit RenderingSWC(GLFWwindow* window);
    ~RenderingSWC() override;

    // ─── Ports ─────────────────────────────────────────────────────────
    ReceiverPort<ScenarioConfig> port_scenario_config;
    ReceiverPort<EgoState>       port_ego_state;
    ReceiverPort<RoadGeometry>   port_road_geometry;
    ReceiverPort<RoadFeatures>   port_road_features;
    ReceiverPort<ObjectList>     port_object_list;
    ReceiverPort<Trajectory>     port_best_trajectory;
    ReceiverPort<HudState>       port_hud_state;

    /// Simulation time not yet covered by a fixed step [s].
    void setExtrapolation(float32 seconds) { extrapolation_ = seconds; }
    void cycleCamera();
    void setCamera(render::CameraMode mode) { camera_ = mode; }

protected:
    bool onInit() override;
    bool onConfigure() override;
    void onStep(float dt) override;
    void onShutdown() override;

private:
    GLFWwindow* window_;
    std::unique_ptr<render::WorldRenderer> world_;
    std::unique_ptr<render::HudRenderer>   hud_;
    render::RenderFrame frame_;      ///< Kept between frames: it is large
    render::CameraMode  camera_        = render::CameraMode::CHASE;
    float32             extrapolation_ = 0.0f;
    uint32              last_run_id_   = 0;
};

} // namespace adas

#endif // ADAS_SWC_RENDERING_SWC_HPP
