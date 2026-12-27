#include "swc/RenderingSWC.hpp"
#include "render/HudRenderer.hpp"
#include "render/WorldRenderer.hpp"

#include <GL/glew.h>
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

namespace adas {

RenderingSWC::RenderingSWC(GLFWwindow* window)
    : ComponentBase("RenderingSWC"), window_(window) {}

RenderingSWC::~RenderingSWC() = default;

bool RenderingSWC::onInit() {
    world_ = std::make_unique<render::WorldRenderer>();
    hud_   = std::make_unique<render::HudRenderer>();
    return world_->init() && hud_->init();
}

bool RenderingSWC::onConfigure() {
    return port_scenario_config.isConnected() && port_ego_state.isConnected() &&
           port_road_geometry.isConnected() && port_road_features.isConnected() &&
           port_object_list.isConnected() && port_best_trajectory.isConnected() &&
           port_hud_state.isConnected();
}

void RenderingSWC::cycleCamera() {
    const int next = (static_cast<int>(camera_) + 1) % static_cast<int>(render::CameraMode::COUNT);
    camera_ = static_cast<render::CameraMode>(next);
}

void RenderingSWC::onStep(float dt) {
    frame_.scenario   = port_scenario_config.read();
    frame_.ego        = port_ego_state.read();
    frame_.road       = port_road_geometry.read();
    frame_.features   = port_road_features.read();
    frame_.objects    = port_object_list.read();
    frame_.trajectory = port_best_trajectory.read();
    frame_.hud        = port_hud_state.read();

    // ─── Bring everything that moves to the display time ───────────────
    const float32 lead   = extrapolation_;
    const float32 ego_ds = frame_.ego.speed_kph / 3.6f * lead;
    const float32 ego_dd = frame_.ego.lateral_speed * lead;
    frame_.ego.world_y += ego_ds;
    frame_.ego.lane_x  += ego_dd;
    for (size_t i = 0; i < frame_.objects.count; ++i) {
        auto& o = frame_.objects.objects[i];
        o.s += o.speed * lead;
        o.d += o.lateral_speed * lead;
        o.y  = o.s - frame_.ego.world_y;
        o.x  = o.d - frame_.ego.lane_x;
    }
    for (size_t i = 0; i < frame_.trajectory.point_count; ++i) {
        frame_.trajectory.points[i].y -= ego_ds;
    }

    frame_.time    = frame_.scenario.elapsed + lead;
    frame_.dt      = dt;
    frame_.new_run = frame_.scenario.run_id != last_run_id_;
    frame_.camera  = camera_;
    frame_.auto_cycle = frame_.scenario.duration > 0.0f;

    glfwGetFramebufferSize(window_, &frame_.width, &frame_.height);
    if (frame_.width <= 0 || frame_.height <= 0) return;   // minimised
    last_run_id_ = frame_.scenario.run_id;                 // only once an image of the new run is drawn

    world_->render(frame_);
    hud_->render(frame_, [this](float32 s, float32 d, float32 h) {
        return world_->project(frame_, s, d, h);
    });
}

void RenderingSWC::onShutdown() {
    hud_.reset();
    world_.reset();
}

} // namespace adas
