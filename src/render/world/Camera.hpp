#ifndef ADAS_RENDER_WORLD_CAMERA_HPP
#define ADAS_RENDER_WORLD_CAMERA_HPP

/**
 * @file Camera.hpp
 * @brief The three views and the transitions between them.
 *
 * Views are described in road coordinates relative to the ego vehicle, so the
 * camera follows every bend without having to chase a world position; at speed
 * that would leave it trailing behind the car.
 */

#include "Frame.hpp"
#include "render/RenderFrame.hpp"
#include <glm/gtc/matrix_transform.hpp>

namespace adas::render::world {

class CameraRig {
public:
    void update(const RenderFrame& frame) {
        const float32 speed = frame.ego.speed_kph / 3.6f;
        if (frame.new_run || !started_) {
            d_         = frame.ego.lane_x;
            speed_     = speed;
            mode_      = frame.camera;
            blend_     = 1.0f;
            from_ = shown_ = view(mode_, frame.ego.lane_x);
            started_   = true;
            return;
        }
        const float32 dt = std::clamp(frame.dt, 0.0f, 0.1f);
        d_     += (frame.ego.lane_x - d_) * (1.0f - std::exp(-2.6f * dt));
        speed_ += (speed - speed_) * (1.0f - std::exp(-1.2f * dt));
        if (frame.camera != mode_) {
            mode_  = frame.camera;
            from_  = shown_;
            blend_ = 0.0f;
        }
        blend_ = std::min(1.0f, blend_ + dt / 0.9f);
        const float32 t = blend_ * blend_ * (3.0f - 2.0f * blend_);
        const View    to = view(mode_, frame.ego.lane_x);
        shown_ = { glm::mix(from_.eye, to.eye, t), glm::mix(from_.target, to.target, t), from_.fov + (to.fov - from_.fov) * t };
    }

    glm::vec3 eye(const RoadFrame& road) const    { return at(road, shown_.eye); }
    /// Distance ahead of the ego (negative behind it), height above the road, d.
    const glm::vec3& eyeOnRoad() const            { return shown_.eye; }
    glm::mat4 viewMatrix(const RoadFrame& road) const {
        return glm::lookAt(eye(road), at(road, shown_.target), glm::vec3(0, 1, 0));
    }
    glm::mat4 projection(int width, int height) const {
        const float32 aspect = static_cast<float32>(width) / static_cast<float32>(std::max(height, 1));
        // Below 16:9 widen the vertical angle instead of cutting off the neighbouring lanes.
        const float32 half = std::tan(0.5f * glm::radians(shown_.fov)) * std::max(1.0f, 1.5f / aspect);
        return glm::perspective(2.0f * std::atan(half), aspect, 0.25f, 3000.0f);
    }

    /// The ego would fill the image from inside its own body.
    boolean showsEgo() const { return shown_.eye.x < -3.2f || shown_.eye.y > 3.4f; }
    float32 behind() const   { return shown_.eye.x; }

private:
    struct View {
        glm::vec3 eye{ 0.0f };      ///< s relative to the ego, height, d
        glm::vec3 target{ 0.0f };
        float32   fov = 45.0f;      ///< Vertical, degrees
    };

    View view(CameraMode mode, float32 ego_d) const {
        switch (mode) {
        case CameraMode::BIRDS_EYE:
            return { { -31.0f, 34.0f, 0.55f * d_ }, { 25.0f, 0.0f, 0.55f * d_ }, 42.0f };
        case CameraMode::DRIVER:
            return { { 0.55f, 1.28f, ego_d }, { 30.0f, 0.62f, ego_d }, 46.0f };
        case CameraMode::CHASE:
        case CameraMode::COUNT:
            break;
        }
        const float32 back = 7.8f + 0.030f * speed_;
        return { { -back, 3.15f + 0.010f * speed_, d_ }, { 5.0f, 0.28f, 0.55f * d_ + 0.45f * ego_d }, 47.0f };
    }

    static glm::vec3 at(const RoadFrame& road, const glm::vec3& p) {
        return road.place(road.egoS() + p.x, p.z, p.y).pos;
    }

    View       from_, shown_;
    CameraMode mode_    = CameraMode::CHASE;
    float32    blend_   = 1.0f;
    float32    d_       = 0.0f;
    float32    speed_   = 0.0f;
    boolean    started_ = false;
};

} // namespace adas::render::world

#endif // ADAS_RENDER_WORLD_CAMERA_HPP
