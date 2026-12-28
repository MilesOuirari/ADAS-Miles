#include "sensor.hpp"
#include "world/RoadMath.hpp"
#include <algorithm>
#include <cmath>

namespace miles::demo {
namespace {

constexpr float kLensToBumper = 1.70f;      ///< [m]
constexpr float kLensHeight   = 1.25f;
constexpr float kHalfView     = 0.58f;      ///< Half of the horizontal field of view: a usual phone [rad]
constexpr float kFindAfter    = 0.35f;      ///< In sight before it is reported [s]
constexpr float kLoseAfter    = 0.40f;      ///< Out of sight before it is dropped [s]
constexpr float kLaneReach    = 55.0f;      ///< [m]
constexpr float kNoLine       = 6.0f;       ///< Own lines need at least this much in view [m]
constexpr float kJunctionEnd  = 26.0f;      ///< Markings begin again this far behind a stop line [m]

ObjClass classOf(adas::ObjectClass c) {
    switch (c) {
        case adas::ObjectClass::BUS:        return ObjClass::BUS;
        case adas::ObjectClass::TRUCK:      return ObjClass::TRUCK;
        case adas::ObjectClass::BIKE:       return ObjClass::MOTORCYCLE;
        case adas::ObjectClass::PEDESTRIAN: return ObjClass::PERSON;
        case adas::ObjectClass::CAR:        break;
    }
    return ObjClass::CAR;
}

/// Farthest distance at which the detector finds a class.
float reachOf(ObjClass c) {
    switch (c) {
        case ObjClass::PERSON:     return 45;
        case ObjClass::MOTORCYCLE: return 60;
        default:                   return 80;
    }
}

/// Part of the picture an object covers.
struct Outline { float left, right, top, distance; };

float wrapped(float a) { return std::remainder(a, 6.2831853f); }
float step(float v, float to, float most) { return v + std::clamp(to - v, -most, most); }

/// Slow error between about -1 and 1.
float drift(double t, double phase) { return static_cast<float>(0.62 * std::sin(1.9 * t + phase) + 0.38 * std::sin(0.83 * t + 2.7 * phase)); }

/// Cubic through points by least squares. The abscissa is scaled to about 0..1 to keep the numbers small.
struct Cubic {
    double a[4][5] = {};
    static constexpr double kScale = 50;
    void add(double x, double y) {
        const double p[4] = {1, x / kScale, x * x / (kScale * kScale), x * x * x / (kScale * kScale * kScale)};
        for (int r = 0; r < 4; ++r) {
            for (int c = 0; c < 4; ++c) a[r][c] += p[r] * p[c];
            a[r][4] += p[r] * y;
        }
    }
    bool solve(LaneLine& out) {
        for (int i = 0; i < 4; ++i) {
            int best = i;
            for (int r = i + 1; r < 4; ++r) if (std::fabs(a[r][i]) > std::fabs(a[best][i])) best = r;
            if (std::fabs(a[best][i]) < 1e-9) return false;
            std::swap(a[i], a[best]);
            for (int r = 0; r < 4; ++r) {
                if (r == i) continue;
                const double f = a[r][i] / a[i][i];
                for (int c = i; c < 5; ++c) a[r][c] -= f * a[i][c];
            }
        }
        out.c0 = static_cast<float>(a[0][4] / a[0][0]);
        out.c1 = static_cast<float>(a[1][4] / a[1][1] / kScale);
        out.c2 = static_cast<float>(a[2][4] / a[2][2] / (kScale * kScale));
        out.c3 = static_cast<float>(a[3][4] / a[3][3] / (kScale * kScale * kScale));
        return true;
    }
};

} // namespace

void Sensor::look(const World& w, float turning, float slip, float dt) {
    time_ += static_cast<double>(dt);
    measure(w, turning, slip, dt);
    publish();
    readLanes(w, slip, dt);
}

void Sensor::lookAway() {
    tracks_.clear();
    seen_.clear();
    lead_ = 0;
}

void Sensor::newRoad() {
    lookAway();
    lane_ = adas::kEgoDefaultLane;
    std::fill(std::begin(sight_), std::end(sight_), 0.0f);
    sight_[1] = sight_[2] = 1;
}

void Sensor::measure(const World& w, float turning, float slip, float dt) {
    const adas::EgoState& ego = w.ego;
    const adas::PlanePose at = adas::roadToPlane(w.road, ego.world_y, ego.lane_x);
    const float own = at.heading + slip, sn = std::sin(own), cs = std::cos(own);
    const float speed = ego.speed_kph / 3.6f;

    for (Seen& s : seen_) s.in_sight = false;
    std::vector<Outline> outlines;
    std::vector<size_t>  order;
    std::vector<Track>   found(w.objects.count);
    outlines.reserve(w.objects.count);

    for (size_t i = 0; i < w.objects.count; ++i) {
        const adas::ObjectData& o = w.objects.objects[i];
        const adas::PlanePose p = adas::roadToPlane(w.road, o.s, o.d);
        const float dx = p.x - at.x, dy = p.y - at.y;
        const float ahead = dx * sn + dy * cs - 0.5f * adas::kEgoLength, right = dx * cs - dy * sn;     // middle, from our bumper
        const float road = wrapped(p.heading - own), facing = wrapped(road + o.yaw);
        const float along = std::fabs(std::cos(facing)), across = std::fabs(std::sin(facing));

        Track& t = found[i];
        t.cls    = classOf(o.class_id);
        t.length = o.length; t.width = o.width; t.height = o.height;
        t.x      = ahead - 0.5f * (o.length * along + o.width * across);
        t.y      = right - 0.5f * o.length * std::sin(facing) * along;
        // Our axes turn with us, so standing things move in them.
        t.vx     = o.speed * std::cos(road) - o.lateral_speed * std::sin(road) - speed + turning * right;
        t.vy     = o.speed * std::sin(road) + o.lateral_speed * std::cos(road) - turning * (ahead + 0.5f * adas::kEgoLength);
        t.ax     = o.accel - ego.accel;
        t.heading = facing;
        t.body   = {0.5f * (o.length * along + o.width * across), 0.5f * o.length * std::sin(facing) * along, o.length, o.width, o.height};
        t.in_path = std::fabs(o.d - ego.lane_x) < 0.5f * (o.width * std::fabs(std::cos(o.yaw)) + o.length * std::fabs(std::sin(o.yaw))) + 0.5f * adas::kEgoWidth;

        const float half = 0.5f * (o.width * along + o.length * across);
        const float depth = std::max(t.x + kLensToBumper, 0.5f), far = depth + o.length * along + o.width * across;
        outlines.push_back({std::min(std::atan2(right - half, depth), std::atan2(right - half, far)),
                            std::max(std::atan2(right + half, depth), std::atan2(right + half, far)),
                            (o.height - kLensHeight) / depth, depth});
        if (t.x > -kLensToBumper && t.x < reachOf(t.cls)) order.push_back(i);
    }
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return outlines[a].distance < outlines[b].distance; });

    for (size_t n = 0; n < order.size(); ++n) {
        const size_t i = order[n];
        const Outline& mine = outlines[i];
        // Part that is inside the picture and not behind something that stands as high or higher.
        constexpr int kRays = 9;
        int free = 0;
        for (int r = 0; r < kRays; ++r) {
            const float a = mine.left + (mine.right - mine.left) * (static_cast<float>(r) + 0.5f) / kRays;
            bool open = std::fabs(a) < kHalfView;
            for (size_t m = 0; open && m < n; ++m) {
                const Outline& near = outlines[order[m]];
                open = a < near.left || a > near.right || near.top < mine.top;
            }
            free += open;
        }

        const adas::ObjectData& o = w.objects.objects[i];
        const uint32_t name = o.id;
        auto s = std::find_if(seen_.begin(), seen_.end(), [name](const Seen& k) { return k.known_as == name; });
        const bool reported = s != seen_.end() && s->track.id;
        if (free < (reported ? 2 : 4)) continue;             // staying in sight takes less than being found
        if (s == seen_.end()) {
            seen_.push_back({});
            s = seen_.end() - 1;
            s->known_as = name;
            s->phase = 0.0061 * (((name + 17 * seed_) * 2654435761u) >> 20);
        }
        Track t = found[i];
        const float error = drift(time_, s->phase);
        t.sigma_x = 0.25f + 0.018f * std::max(t.x, 0.0f);
        t.x += error * t.sigma_x;
        t.y += 0.05f * drift(1.3 * time_, s->phase + 1) * (1.0f + 0.02f * mine.distance);
        t.vx += 0.25f * drift(1.1 * time_, s->phase + 2);
        t.score = 0.92f - 0.004f * mine.distance;
        t.id  = s->track.id;
        t.age = s->track.age + (t.id ? dt : 0.0f);
        // Which way somebody faces shows from near, and after a few pictures.
        const float clear = t.cls == ObjClass::PERSON ? 30.0f : 60.0f;
        t.heading_sigma = s->visible > kFindAfter + 0.4f && mine.distance < clear ? (t.cls == ObjClass::PERSON ? 0.4f : 0.12f) : kInf;
        s->track = t;
        s->in_sight = true;
        s->along = std::fabs(o.yaw) < 0.8f;
        s->visible += dt;
        if (!t.id && s->visible >= kFindAfter) s->track.id = next_id_++;

        // The width is only usable while both sides are in the picture.
        const bool whole = mine.left > -kHalfView && mine.right < kHalfView;
        s->trust = t.x < (s->track.reliable ? 74.0f : 68.0f) && whole && t.id ? std::min(s->trust + dt, 1.0f) : 0.0f;
    }

    for (Seen& s : seen_) {
        if (s.in_sight) continue;
        s.visible = 0;
        s.track.unseen += dt;
        s.track.x  += s.track.vx * dt;
        s.track.y  += s.track.vy * dt;
        s.track.age += dt;
        s.trust = std::min(s.trust, 0.6f);
    }
    seen_.erase(std::remove_if(seen_.begin(), seen_.end(), [](const Seen& s) {
        const Track& t = s.track;
        return !s.in_sight && (!t.id || t.unseen > kLoseAfter || t.x < -kLensToBumper || t.x > reachOf(t.cls) + 3);
    }), seen_.end());
}

void Sensor::publish() {
    tracks_.clear();
    lead_ = 0;
    float nearest = kInf;
    for (Seen& s : seen_) {
        Track& t = s.track;
        if (!t.id) continue;
        t.reliable = s.trust > 0.5f;
        t.ttc = t.vx < -0.5f ? std::max(t.x, 0.0f) / -t.vx : kInf;
        tracks_.push_back(t);
        if (t.in_path && t.reliable && s.along && t.cls != ObjClass::PERSON && t.x < nearest) { nearest = t.x; lead_ = t.id; }
    }
    std::sort(tracks_.begin(), tracks_.end(), [](const Track& a, const Track& b) { return a.x < b.x; });
}

void Sensor::readLanes(const World& w, float slip, float dt) {
    using adas::kLaneWidth, adas::kRoadHalfWidth, adas::kNumLanes;
    const adas::EgoState& ego = w.ego;
    // The own lane changes only when we are clearly across the line.
    const int nearest = adas::nearestLane(ego.lane_x);
    if (nearest != lane_ && std::fabs(ego.lane_x - adas::laneCenter(lane_)) > 0.5f * kLaneWidth + 0.15f) lane_ = nearest;

    const float lens = ego.world_y + 0.5f * adas::kEgoLength - kLensToBumper;
    float reach = kLaneReach;
    for (size_t i = 0; i < w.features.intersection_count; ++i) {
        const float begin = w.features.intersections[i].stop_line_s - lens;
        if (begin + kJunctionEnd > 0) { reach = std::min(reach, begin); break; }
    }
    bool ramp = false;
    for (size_t i = 0; i < w.features.ramp_count; ++i) {
        ramp = ramp || (w.features.ramps[i].start_s < lens + 5 && w.features.ramps[i].end_s > lens + 10);
    }

    const adas::PlanePose at = adas::roadToPlane(w.road, lens, ego.lane_x);
    const float own = at.heading + slip, sn = std::sin(own), cs = std::cos(own);
    LaneLine* const lines[4] = {&lanes_.left2, &lanes_.left, &lanes_.right, &lanes_.right2};
    for (int i = 0; i < 4; ++i) {
        const int  line = lane_ - 1 + i;                      // 0 = left edge of the road, kNumLanes = right edge
        const bool own_line = i == 1 || i == 2;
        const bool exists = line >= 0 && line <= kNumLanes + (ramp ? 1 : 0);
        const float seen_to = std::min(reach, own_line ? kLaneReach : 38.0f);
        const bool visible = exists && seen_to > 4 + kNoLine;
        sight_[i] = step(sight_[i], visible ? 1.0f : 0.0f, dt / 0.35f);
        LaneLine& l = *lines[i];
        if (visible) {
            Cubic fit;
            for (int k = 0; k < 14; ++k) {
                const float x = -6 + (seen_to + 6) * static_cast<float>(k) / 13;
                const adas::PlanePose p = adas::roadToPlane(w.road, lens + x, -kRoadHalfWidth + kLaneWidth * static_cast<float>(line));
                const float dx = p.x - at.x, dy = p.y - at.y;
                fit.add(static_cast<double>(dx * sn + dy * cs), static_cast<double>(dx * cs - dy * sn));
            }
            fit.solve(l);
            l.c0 += 0.02f * drift(time_, i);
            l.c1 += 0.0006f * drift(1.4 * time_, i + 0.5);
            l.x_begin = 4;
            l.x_end   = seen_to;
            l.dashed  = line > 0 && line < kNumLanes + (ramp ? 1 : 0);
        } else if (!exists) {
            sight_[i] = 0;
        }
        l.confidence = sight_[i] < 0.05f ? 0.0f : sight_[i] * (own_line ? 0.95f : 0.65f);
    }
    lanes_.width     = kLaneWidth;
    lanes_.curvature = adas::sampleRoad(w.road, ego.world_y).curvature;
    lanes_.valid     = std::min(sight_[1], sight_[2]) > 0.3f;
}

} // namespace miles::demo
