#include "camera.hpp"

namespace miles::view {
namespace {

constexpr float kHalfLength = 2.39f, kHalfWidth = 0.96f;     // own car

} // namespace

Camera::Shot Camera::shotFor(ViewAngle angle, float aspect, float speed) {
    Shot s;
    const float tall = 1.0f - smoothstep(0.75f, 1.6f, aspect);          // 1 = portrait
    const float fast = smoothstep(8.0f, 36.0f, speed);
    float size = 0, low = 0;    // width of the car as a share of the free part, height of its rear end (-1..1)
    switch (angle) {
        case ViewAngle::TOP:
            s.back = mix(20.0f, 17.0f, tall);
            s.up   = mix(30.0f, 40.0f, tall);
            size   = mix(0.080f, 0.155f, tall) * mix(1.0f, 0.62f, fast);
            low    = mix(-0.72f, -0.66f, tall);
            break;
        case ViewAngle::DRIVER:
            s.back   = -1.10f;
            s.up     = 1.36f;
            s.half_w = mix(0.62f, 0.44f, tall);
            s.half_h = s.half_w / aspect;
            s.pitch  = std::atan(mix(-0.05f, 0.12f, tall) * s.half_h + 0.03f);
            s.turn   = 0.35f;
            return s;
        case ViewAngle::CHASE:
        case ViewAngle::COUNT:
            s.back = mix(9.2f, 10.6f, tall) + 1.6f * fast;
            s.up   = mix(3.5f, 5.0f, tall) + 0.7f * fast;
            size   = mix(0.40f / std::max(aspect, 1.0f), 0.43f, tall) * mix(1.0f, 0.86f, fast);
            low    = mix(-0.78f, -0.72f, tall);
            s.turn = 1.0f;
            break;
    }
    const float distance = std::hypot(s.back - kHalfLength, s.up - 0.6f);
    s.half_w = kHalfWidth / (distance * size);
    s.half_h = s.half_w / aspect;
    // Tilted so that the rear end of the car is at height `low` in the free part.
    s.pitch = std::atan2(s.up - 0.2f, s.back - kHalfLength) + std::atan(low * s.half_h);
    return s;
}

void Camera::update(const ViewOptions& o, int width, int height, float speed, float curvature, float x_own, float dt) {
    dt = std::isfinite(dt) ? clamp(dt, 0.0f, 0.1f) : 0.0f;
    const auto share = [](float v) { return std::isfinite(v) ? clamp(v, 0.0f, 0.9f) : 0.0f; };
    float cover[4] = {share(o.cover_left), share(o.cover_top), share(o.cover_right), share(o.cover_bottom)};
    for (int k = 0; k < 2; ++k) {              // at least a fifth stays free in both directions
        const float sum = cover[k] + cover[k + 2];
        if (sum > 0.8f) { cover[k] *= 0.8f / sum; cover[k + 2] *= 0.8f / sum; }
    }
    if (!started_) {
        for (int k = 0; k < 4; ++k) cover_[k] = cover[k];
        speed_ = speed;
        angle_ = o.angle;
        look_ = 0;
        blend_ = 1;
    }
    for (int k = 0; k < 4; ++k) cover_[k] += (cover[k] - cover_[k]) * approach(dt, 0.15f);
    speed_ += (speed - speed_) * approach(dt, 1.5f);
    look_  += (clamp(16.0f * curvature, -0.22f, 0.22f) - look_) * approach(dt, 0.7f);

    const float free_w = 1.0f - cover_[0] - cover_[2], free_h = 1.0f - cover_[1] - cover_[3];
    const float aspect = clamp(static_cast<float>(width) * free_w / (static_cast<float>(height) * free_h), 0.3f, 4.0f);
    if (o.angle != angle_) { angle_ = o.angle; from_ = now_; blend_ = 0; }
    blend_ = std::min(1.0f, blend_ + dt / 0.8f);
    const Shot to = shotFor(angle_, aspect, speed_);
    if (blend_ < 1.0f && started_) {
        const float t = smoothstep(0.0f, 1.0f, blend_);
        now_ = {mix(from_.back, to.back, t), mix(from_.up, to.up, t), mix(from_.pitch, to.pitch, t),
                mix(from_.half_w, to.half_w, t), mix(from_.half_h, to.half_h, t), mix(from_.turn, to.turn, t)};
    } else {
        now_ = to;
    }
    started_ = true;
    own_car = smoothstep(1.5f, 5.0f, now_.back);
    above = smoothstep(8.0f, 26.0f, now_.up);
    narrow = std::min(now_.half_w / free_w, now_.half_h / free_h);

    // Looks into the bend: the eye moves around the own car.
    const float yaw = look_ * now_.turn, sn = std::sin(yaw), cs = std::cos(yaw);
    eye = {x_own - now_.back * cs, now_.up, -now_.back * sn};
    const V3 forward{std::cos(now_.pitch) * cs, -std::sin(now_.pitch), std::cos(now_.pitch) * sn};
    M4 lens = perspective(now_.half_w, now_.half_h, 0.35f, 600.0f);
    // The lens belongs to the free part; move and shrink it there.
    const float ox = cover_[0] - cover_[2], oy = cover_[3] - cover_[1];
    for (int c = 0; c < 4; ++c) {
        lens.at(0, c) = free_w * lens.at(0, c) + ox * lens.at(3, c);
        lens.at(1, c) = free_h * lens.at(1, c) + oy * lens.at(3, c);
    }
    view_proj = lens * lookAt(eye, eye + forward);

    const V3 right = normalize(cross(forward, {0, 1, 0})), up = cross(right, forward);
    ray_x = (now_.half_w / free_w) * right;
    ray_y = (now_.half_h / free_h) * up;
    ray_z = forward - ox * ray_x - oy * ray_y;
}

} // namespace miles::view
