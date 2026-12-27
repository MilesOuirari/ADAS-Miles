#ifndef ADAS_RENDER_WORLD_FRAME_HPP
#define ADAS_RENDER_WORLD_FRAME_HPP

/**
 * @file Frame.hpp
 * @brief Per-image data shared by all shaders, and the road in scene space.
 */

#include "Mesh.hpp"
#include "world/RoadMath.hpp"

namespace adas::render::world {

/// std140 block `Frame` in Shaders.hpp.
struct FrameUniforms {
    glm::mat4 view_proj;
    glm::mat4 inv_view_proj;
    glm::mat4 light_vp;
    glm::vec4 camera, cam_right, cam_up;
    glm::vec4 sun_dir, sun_color;
    glm::vec4 amb_sky, amb_ground;
    glm::vec4 zenith, horizon, glow, cloud, hill;
    glm::vec4 grass_a, grass_b;
    glm::vec4 road, plane;
};
static_assert(sizeof(FrameUniforms) == 3 * 64 + 16 * 16, "FrameUniforms must match the std140 layout");

/// Texture coordinates of patterns repeat within this distance, so s and plane
/// positions can be wrapped to keep single precision on long drives. A multiple
/// of every pattern period: 6, 9, 18, 30, 36, 40, 120, 150 and 240 m.
constexpr float32 kPatternWrap = 3600.0f;

/// Straight continuation of the published road beyond its window plus the
/// transform (s, d) → scene, relative to the ego vehicle.
class RoadFrame {
public:
    static constexpr size_t kSamples = 440;

    struct Pose { glm::vec3 pos; float32 heading; };

    void update(const RoadGeometry& road, float32 ego_s, float32 ego_d) {
        ego_s_ = ego_s;
        ego_d_ = ego_d;
        const PlanePose ego = roadToPlane(road, ego_s, ego_d);
        origin_x_ = ego.x;
        origin_y_ = ego.y;
        first_s_  = road.count > 0 ? road.samples[0].s : ego_s - 120.0f;

        RoadSample r = sampleRoad(road, first_s_);
        for (size_t i = 0; i < kSamples; ++i) {
            if (i < road.count) {
                r = road.samples[i];
            } else if (i > 0) {
                // The bend eases out: a hard straight would show a kink when seen from above.
                r.curvature *= 0.985f;
                r.heading   += r.curvature * kRoadSampleStep;
                r.x         += std::sin(r.heading) * kRoadSampleStep;
                r.y         += std::cos(r.heading) * kRoadSampleStep;
            }
            texels_[i] = { r.x - origin_x_, -(r.y - origin_y_), r.heading, 0.0f };
        }
    }

    /// Scene position `height` above (s, d) with absolute s.
    Pose place(float32 s, float32 d, float32 height = 0.0f) const {
        const float32 f = std::clamp((s - first_s_) / kRoadSampleStep, 0.0f, static_cast<float32>(kSamples) - 1.001f);
        const size_t  i = static_cast<size_t>(f);
        const glm::vec4 r = glm::mix(texels_[i], texels_[i + 1], f - static_cast<float32>(i));
        const float32 c = std::cos(r.z), sn = std::sin(r.z);
        return { { r.x + d * c, height, r.y + d * sn }, r.z };
    }

    float32 egoS() const { return ego_s_; }
    float32 egoD() const { return ego_d_; }
    const std::array<glm::vec4, kSamples>& texels() const { return texels_; }

    glm::vec4 roadUniform() const {
        return { first_s_ - ego_s_, static_cast<float32>(kSamples - 1), std::fmod(ego_s_, kPatternWrap), ego_d_ };
    }
    /// Ego position as scene x, z.
    glm::vec4 planeUniform() const {
        return { std::fmod(origin_x_, kPatternWrap), std::fmod(-origin_y_, kPatternWrap), 0.0f, 0.0f };
    }
    glm::dvec2 origin() const { return { static_cast<float64>(origin_x_), -static_cast<float64>(origin_y_) }; }

private:
    std::array<glm::vec4, kSamples> texels_{};
    float32 first_s_ = 0.0f;
    float32 ego_s_ = 0.0f, ego_d_ = 0.0f;
    float32 origin_x_ = 0.0f, origin_y_ = 0.0f;
};

/// Local (forward, up, right) → scene for something standing on the road plane.
inline glm::mat4 standing(const glm::vec3& pos, float32 heading) {
    const float32 s = std::sin(heading), c = std::cos(heading);
    return { glm::vec4(s, 0.0f, -c, 0.0f), glm::vec4(0.0f, 1.0f, 0.0f, 0.0f),
             glm::vec4(c, 0.0f, s, 0.0f), glm::vec4(pos, 1.0f) };
}

inline Instance makeInstance(const glm::mat4& m, float32 rel_s, float32 d) {
    Instance i{};
    const glm::mat4 t = glm::transpose(m);
    i.row0 = t[0];
    i.row1 = t[1];
    i.row2 = t[2];
    i.paint = { 1.0f, 1.0f, 1.0f, rel_s };
    i.cloth = { 1.0f, 1.0f, 1.0f, d };
    i.view.x = 1.0f;
    return i;
}

} // namespace adas::render::world

#endif // ADAS_RENDER_WORLD_FRAME_HPP
