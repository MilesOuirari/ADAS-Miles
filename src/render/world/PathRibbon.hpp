#ifndef ADAS_RENDER_WORLD_PATH_RIBBON_HPP
#define ADAS_RENDER_WORLD_PATH_RIBBON_HPP

/**
 * @file PathRibbon.hpp
 * @brief Planned path as a ribbon on the road, and its colour and motion state.
 */

#include "Frame.hpp"
#include "render/RenderFrame.hpp"

namespace adas::render::world {

/// Display colours of the assistance layer (sRGB, not affected by scene lighting).
namespace accent {
    const glm::vec3 kIntent    { 0x2F / 255.0f, 0x7B / 255.0f, 0xFF / 255.0f };
    const glm::vec3 kCaution   { 0xFF / 255.0f, 0xB0 / 255.0f, 0x20 / 255.0f };
    const glm::vec3 kEmergency { 0xFF / 255.0f, 0x3B / 255.0f, 0x30 / 255.0f };
    const glm::vec3 kNeutral   { 0.90f, 0.94f, 1.0f };
} // namespace accent

class PathRibbon {
public:
    void init() { buffer_.create({ 4 }, 0); }

    void update(const RenderFrame& frame) {
        const Trajectory& t = frame.trajectory;
        const boolean shown = frame.ego.autopilot_engaged && t.valid && t.point_count >= 2;
        const float32 dt    = std::clamp(frame.dt, 0.0f, 0.1f);

        // ─── State, smoothed ───────────────────────────────────────────
        const float32 reach  = shown ? std::max(0.0f, t.points[t.point_count - 1].y - kStart) : 0.0f;
        const float32 alpha  = shown ? std::clamp((reach - 0.6f) / 2.4f, 0.0f, 1.0f) : 0.0f;
        const glm::vec3 tint = !shown || !isBraking(frame) ? accent::kIntent
                             : t.maneuver == Maneuver::EMERGENCY_BRAKE ? accent::kEmergency : accent::kCaution;
        const float32 k = frame.new_run ? 1.0f : 1.0f - std::exp(-9.0f * dt);
        length_ += (reach - length_) * k;
        alpha_  += (alpha - alpha_) * k;
        color_  += (tint - color_) * k;
        // A warning may cover more of the road; the everyday path stays see-through.
        fill_   += ((tint == accent::kIntent ? 0.30f : 0.50f) - fill_) * k;
        flow_    = frame.new_run ? 0.0f : std::fmod(flow_ + dt * (1.0f + 0.45f * frame.ego.speed_kph / 3.6f), kFlowPeriod);

        // ─── Geometry in road coordinates ──────────────────────────────
        points_.clear();
        if (!shown || alpha_ < 0.01f || length_ < 0.3f) return;
        const float32 end   = kStart + std::min(length_, reach);
        const int     steps = std::clamp(static_cast<int>((end - kStart) / 1.2f), 6, 140);
        for (int i = 0; i <= steps; ++i) {
            const float32 y = kStart + (end - kStart) * static_cast<float32>(i) / static_cast<float32>(steps);
            const glm::vec2 p = lateral(t, y);   // d and its slope
            const glm::vec2 side = glm::vec2(-p.y, 1.0f) / std::sqrt(1.0f + p.y * p.y) * kHalfWidth;
            for (const float32 u : { -1.0f, 1.0f }) points_.push_back({ y + u * side.x, p.x + u * side.y, u, y - kStart });
        }
        buffer_.fill(points_);
    }

    void draw(Shader& shader) const {
        if (points_.empty()) return;
        shader.set("u_color", color_);
        shader.set("u_length", std::max(length_, 0.3f));
        shader.set("u_flow", flow_);
        shader.set("u_alpha", alpha_);
        shader.set("u_fill", fill_);
        buffer_.bind();
        glDrawArrays(GL_TRIANGLE_STRIP, 0, static_cast<GLsizei>(points_.size()));
    }

private:
    static constexpr float32 kStart      = 0.5f * kEgoLength + 0.15f;
    static constexpr float32 kHalfWidth  = 0.88f;
    static constexpr float32 kFlowPeriod = 11.0f;   ///< Matches the wave length in the shader

    static boolean isBraking(const RenderFrame& frame) {
        const Trajectory& t = frame.trajectory;
        if (t.maneuver == Maneuver::EMERGENCY_BRAKE) return true;
        return frame.ego.accel < -2.8f && frame.ego.speed_kph > 5.0f;
    }

    /// Cubic Hermite through the trajectory points: d and dd/ds at distance y.
    static glm::vec2 lateral(const Trajectory& t, float32 y) {
        const size_t n = t.point_count;
        size_t i = 0;
        while (i + 2 < n && t.points[i + 1].y < y) ++i;
        const auto slope = [&](size_t a, size_t b) {
            const float32 dy = t.points[b].y - t.points[a].y;
            return dy > 0.05f ? (t.points[b].x - t.points[a].x) / dy : 0.0f;
        };
        const auto& p = t.points[i];
        const auto& q = t.points[i + 1];
        const float32 h = q.y - p.y;
        if (h < 0.05f) return { q.x, 0.0f };
        const float32 m0 = slope(i > 0 ? i - 1 : i, i + 1), m1 = slope(i, i + 2 < n ? i + 2 : i + 1);
        const float32 u = std::clamp((y - p.y) / h, 0.0f, 1.0f), u2 = u * u, u3 = u2 * u;
        const float32 d = (2 * u3 - 3 * u2 + 1) * p.x + (u3 - 2 * u2 + u) * h * m0 + (3 * u2 - 2 * u3) * q.x + (u3 - u2) * h * m1;
        const float32 g = ((6 * u2 - 6 * u) * (p.x - q.x)) / h + (3 * u2 - 4 * u + 1) * m0 + (3 * u2 - 2 * u) * m1;
        return { d, g };
    }

    StreamBuffer           buffer_;
    std::vector<glm::vec4> points_;
    glm::vec3 color_  = accent::kIntent;
    float32   length_ = 0.0f;
    float32   alpha_  = 0.0f;
    float32   flow_   = 0.0f;
    float32   fill_   = 0.30f;
};

} // namespace adas::render::world

#endif // ADAS_RENDER_WORLD_PATH_RIBBON_HPP
