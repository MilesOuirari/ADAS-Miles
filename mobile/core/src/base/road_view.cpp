#include "miles/road.hpp"
#include <cmath>

namespace miles {
namespace {

/// Turns between road axes (forward, right, down) and camera axes: yaw, then pitch, then roll.
struct Turn {
    float cy, sy, cp, sp, cr, sr;
    explicit Turn(const RoadView& v)
        : cy(std::cos(v.pose.yaw)), sy(std::sin(v.pose.yaw)),
          cp(std::cos(v.pose.pitch + v.pitch_offset)), sp(std::sin(v.pose.pitch + v.pitch_offset)),
          cr(std::cos(v.pose.roll)), sr(std::sin(v.pose.roll)) {}

    Vec3 toCamera(const Vec3& p) const {
        const float x1 = cy * p.x + sy * p.y, y1 = cy * p.y - sy * p.x;
        const float x2 = cp * x1 + sp * p.z, z2 = cp * p.z - sp * x1;
        return {x2, cr * y1 + sr * z2, cr * z2 - sr * y1};
    }
    Vec3 toRoad(const Vec3& c) const {
        const float y1 = cr * c.y - sr * c.z, z2 = sr * c.y + cr * c.z;
        const float x1 = cp * c.x - sp * z2, z1 = sp * c.x + cp * z2;
        return {cy * x1 - sy * y1, sy * x1 + cy * y1, z1};
    }
};

} // namespace

bool RoadView::toRoad(float u, float v, float& x, float& y) const {
    const Vec3 ray = Turn(*this).toRoad({1.0f, (u - cam.cx) / cam.fx, (v - cam.cy) / cam.fy});
    if (ray.z < 1e-4f || ray.x <= 0) return false;
    const float s = pose.height / ray.z;
    x = s * ray.x;
    y = s * ray.y;
    return true;
}

bool RoadView::toPixel(float x, float y, float z, float& u, float& v) const {
    const Vec3 c = Turn(*this).toCamera({x, y, pose.height - z});
    if (c.x < 0.05f) return false;
    u = cam.cx + cam.fx * c.y / c.x;
    v = cam.cy + cam.fy * c.z / c.x;
    return true;
}

float RoadView::horizon(float u) const {
    const float pitch = pose.pitch + pitch_offset;
    const float a = (u - cam.cx) / cam.fx;
    return cam.cy - cam.fy * (std::tan(pitch) + std::sin(pose.roll) * a) / std::cos(pose.roll);
}

} // namespace miles
