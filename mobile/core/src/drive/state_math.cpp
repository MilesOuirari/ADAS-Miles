#include "state_math.hpp"
#include <algorithm>
#include <cmath>

namespace miles {
namespace {

constexpr float kPi = 3.14159265f;

float mix(float a, float b, float u) {
    if (!std::isfinite(a) || !std::isfinite(b)) return u < 0.5f ? a : b;
    return a + (b - a) * u;
}

float mixAngle(float a, float b, float u) {
    const float r = a + std::remainder(b - a, 2 * kPi) * u;
    if (std::min(a, b) < 0) return std::remainder(r, 2 * kPi);
    return r < 0 ? r + 2 * kPi : r >= 2 * kPi ? r - 2 * kPi : r;
}

void mixEgo(const EgoMotion& a, const EgoMotion& b, float u, EgoMotion& o) {
    o.speed        = mix(a.speed, b.speed, u);
    o.speed_sigma  = mix(a.speed_sigma, b.speed_sigma, u);
    o.accel        = mix(a.accel, b.accel, u);
    o.lateral      = mix(a.lateral, b.lateral, u);
    o.yaw_rate     = mix(a.yaw_rate, b.yaw_rate, u);
    o.pitch_offset = mix(a.pitch_offset, b.pitch_offset, u);
    if (a.slope_valid && b.slope_valid) o.slope = mix(a.slope, b.slope, u);
    // A jump of more than about 100 m is a corrected position, not a movement.
    if (a.gps_ok && b.gps_ok && std::fabs(a.lat - b.lat) < 0.001 && std::fabs(a.lon - b.lon) < 0.001) {
        o.lat = a.lat + (b.lat - a.lat) * static_cast<double>(u);
        o.lon = a.lon + (b.lon - a.lon) * static_cast<double>(u);
    }
    o.altitude     = mix(a.altitude, b.altitude, u);
    o.heading      = mixAngle(a.heading, b.heading, u);
    o.gps_accuracy = mix(a.gps_accuracy, b.gps_accuracy, u);
}

void mixLine(const LaneLine& a, const LaneLine& b, float u, LaneLine& o) {
    // Lines change their role when the car changes lanes: no sweeping across the road.
    if (a.confidence <= 0 || b.confidence <= 0 || std::fabs(a.c0 - b.c0) > 1) return;
    o.c0 = mix(a.c0, b.c0, u);
    o.c1 = mix(a.c1, b.c1, u);
    o.c2 = mix(a.c2, b.c2, u);
    o.c3 = mix(a.c3, b.c3, u);
    o.x_begin = mix(a.x_begin, b.x_begin, u);
    o.x_end = mix(a.x_end, b.x_end, u);
    o.confidence = mix(a.confidence, b.confidence, u);
}

void mixTrack(const Track& a, const Track& b, float u, Track& o) {
    o = u < 0.5f ? a : b;
    o.score = mix(a.score, b.score, u);
    o.x = mix(a.x, b.x, u);
    o.y = mix(a.y, b.y, u);
    o.vx = mix(a.vx, b.vx, u);
    o.vy = mix(a.vy, b.vy, u);
    o.ax = mix(a.ax, b.ax, u);
    o.sigma_x = mix(a.sigma_x, b.sigma_x, u);
    o.ttc = mix(a.ttc, b.ttc, u);
    o.width = mix(a.width, b.width, u);
    o.height = mix(a.height, b.height, u);
    o.length = mix(a.length, b.length, u);
    o.age = mix(a.age, b.age, u);
    o.unseen = mix(a.unseen, b.unseen, u);
    if (std::isfinite(a.heading_sigma) && std::isfinite(b.heading_sigma)) {
        o.heading = std::remainder(a.heading + std::remainder(b.heading - a.heading, 2 * kPi) * u, 2 * kPi);
        o.heading_sigma = mix(a.heading_sigma, b.heading_sigma, u);
    }
    if (a.body.length > 0 && b.body.length > 0)
        o.body = {mix(a.body.ahead, b.body.ahead, u), mix(a.body.right, b.body.right, u), mix(a.body.length, b.body.length, u),
                  mix(a.body.width, b.body.width, u), mix(a.body.height, b.body.height, u)};
    o.box = {mix(a.box.x0, b.box.x0, u), mix(a.box.y0, b.box.y0, u), mix(a.box.x1, b.box.x1, u), mix(a.box.y1, b.box.y1, u)};
}

const Track* find(const std::vector<Track>& tracks, uint32_t id) {
    for (const Track& o : tracks) if (o.id == id) return &o;
    return nullptr;
}

} // namespace

void advance(Track& o, float dt) {
    const float x = o.x + o.vx * dt + 0.5f * o.ax * dt * dt;
    o.x = o.x >= 0 ? std::max(0.0f, x) : x;
    o.y += o.vy * dt;
    o.vx += o.ax * dt;
    if (std::isfinite(o.ttc)) o.ttc = o.vx < 0 ? std::max(0.0f, o.ttc - dt) : kInf;
    o.age += dt;
    o.unseen = std::max(0.0f, o.unseen + dt);
}

void advance(Track& o, float dt, const EgoMotion& then, const EgoMotion& now) {
    const float speed = then.speed + o.vx, accel = then.accel + o.ax;          // over the ground
    // Below 1 m/s the sign of the speed is noise: a standing car does not start backwards.
    const bool  brakes = accel < 0 ? speed > -1 : accel > 0 && speed < -1;
    const float moving = brakes ? std::min(dt, std::max(0.0f, -speed / accel)) : dt;       // for how long
    const float x = o.x + (speed + 0.5f * accel * moving) * moving - 0.5f * (then.speed + now.speed) * dt;
    const bool  ahead = o.x >= 0;
    advance(o, dt);
    o.x = ahead ? std::max(0.0f, x) : x;
    o.vx = speed + accel * moving - now.speed;
    o.ax = (moving < dt ? 0 : accel) - now.accel;
    if (std::isfinite(o.ttc)) o.ttc = o.vx < -0.1f ? o.x / -o.vx : kInf;
}

void advance(LaneState& lanes, float speed, float yaw_rate, float dt) {
    const float ahead = speed * dt, turn = yaw_rate * dt, aside = 0.5f * ahead * turn;
    for (LaneLine* l : {&lanes.left, &lanes.right, &lanes.left2, &lanes.right2}) {
        if (l->confidence <= 0) continue;
        const float c0 = l->at(ahead) - aside;
        const float c1 = l->c1 + ahead * (2 * l->c2 + 3 * l->c3 * ahead) - turn;
        l->c2 += 3 * l->c3 * ahead;
        l->c0 = c0;
        l->c1 = c1;
        l->x_begin = std::max(0.0f, l->x_begin - ahead);
        l->x_end = std::max(l->x_begin, l->x_end - ahead);
    }
}

void interpolate(const LiveState& a, const LiveState& b, float share, LiveState& out) {
    const float u = std::clamp(share, 0.0f, 1.0f);
    const float span = static_cast<float>(b.t - a.t);
    const LiveState& near = u < 0.5f ? a : b;
    // Everything that cannot be in between comes from the nearer state, events from the earlier one.
    out.demo = near.demo;
    out.ego = near.ego;
    out.pose = near.pose;
    out.cam = near.cam;
    out.around = near.around;
    out.lanes = near.lanes;
    out.view = near.view;
    out.limit = near.limit;
    out.perf = near.perf;
    out.alert = u < 1 ? a.alert : b.alert;
    out.t = a.t + (b.t - a.t) * static_cast<double>(u);

    mixEgo(a.ego, b.ego, u, out.ego);
    if (a.pose.valid == b.pose.valid) {
        out.pose.pitch    = mix(a.pose.pitch, b.pose.pitch, u);
        out.pose.yaw      = mix(a.pose.yaw, b.pose.yaw, u);
        out.pose.roll     = mix(a.pose.roll, b.pose.roll, u);
        out.pose.height   = mix(a.pose.height, b.pose.height, u);
        out.pose.progress = mix(a.pose.progress, b.pose.progress, u);
    }
    mixLine(a.lanes.left, b.lanes.left, u, out.lanes.left);
    mixLine(a.lanes.right, b.lanes.right, u, out.lanes.right);
    mixLine(a.lanes.left2, b.lanes.left2, u, out.lanes.left2);
    mixLine(a.lanes.right2, b.lanes.right2, u, out.lanes.right2);
    if (a.lanes.width > 0 && b.lanes.width > 0) out.lanes.width = mix(a.lanes.width, b.lanes.width, u);
    out.lanes.curvature = mix(a.lanes.curvature, b.lanes.curvature, u);
    if (a.limit.kmh == b.limit.kmh) out.limit.distance = mix(a.limit.distance, b.limit.distance, u);

    out.tracks.clear();
    for (const Track& o : a.tracks) {
        out.tracks.push_back(o);
        if (const Track* later = find(b.tracks, o.id)) mixTrack(o, *later, u, out.tracks.back());
        else if (u < 0.5f) advance(out.tracks.back(), span * u);
        else out.tracks.pop_back();
    }
    if (u >= 0.5f)
        for (const Track& o : b.tracks)
            if (!find(a.tracks, o.id)) { out.tracks.push_back(o); advance(out.tracks.back(), -span * (1 - u)); }
    std::stable_sort(out.tracks.begin(), out.tracks.end(), [](const Track& p, const Track& q) { return p.x < q.x; });

    out.lead_id = find(out.tracks, near.lead_id) ? near.lead_id : 0;
    out.headway = near.headway;
    if (a.lead_id == b.lead_id) out.headway = mix(a.headway, b.headway, u);
}

} // namespace miles
