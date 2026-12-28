#ifndef MILES_TOOLS_VIEW_STREETS_HPP
#define MILES_TOOLS_VIEW_STREETS_HPP

/**
 * @file streets.hpp
 * @brief Invented streets with everything the map of the surroundings can hold, for pictures and tests.
 *
 * The streets stand still in their own axes and the car drives through them, so every moment of a series
 * fits to the one before. The surroundings arrive five times per second and a little late, as on the phone.
 */

#include "miles/surroundings.hpp"
#include "scenes.hpp"

#include <algorithm>
#include <cmath>
#include <memory>
#include <random>

namespace miles::view {

/// Straight road or arc. Offsets across it are positive to the right.
struct Course {
    float x = 0, y = 0, heading = 0, curvature = 0, length = 200;
    Vec3 at(float s, float off = 0) const {                    // z = heading there
        const float h = heading + curvature * s, m = heading + 0.5f * curvature * s;
        const float chord = std::fabs(curvature * s) > 1e-4f ? std::sin(0.5f * curvature * s) / (0.5f * curvature) : s;
        return {x + chord * std::cos(m) - off * std::sin(h), y + chord * std::sin(m) + off * std::cos(h), h};
    }
    /// Way along the road and distance beside it.
    void place(float px, float py, float& s, float& off) const {
        const float dx = px - x, dy = py - y, u = std::cos(heading) * dx + std::sin(heading) * dy, v = std::cos(heading) * dy - std::sin(heading) * dx;
        if (std::fabs(curvature) < 1e-5f) { s = u; off = v; return; }
        const float r = 1.0f / curvature;
        off = r - std::copysign(std::hypot(u, r - v), r);
        s = std::atan2(u, std::fabs(r - v)) * std::fabs(r);
    }
};

struct StreetRoad {
    Course course;
    float  half = 3.5f;                       ///< Half width of the road
    float  walk_left = 0, walk_right = 0;     ///< Pavement beside it, 0 = none
    float  begin = -1e3f, end = 1e3f;         ///< Part of the course that exists
};

class StreetMaker {
public:
    StreetMaker(float speed, Course way) : way_(way), speed_(speed) {}

    // ─── Ground ────────────────────────────────────────────────────────
    std::vector<StreetRoad> roads;            ///< The first one is ours
    struct Patch { Course middle; float half_length, half_width; Surface surface; };
    std::vector<Patch>  patches;              ///< Crossings, stop lines, arrows, car parks
    std::vector<Thing>  things;               ///< x, y and heading in the axes of the street
    std::vector<RoadArm> arms;
    struct Body { ObjClass cls; float x, y, heading, speed; bool knows_heading; float length, width, height; };
    std::vector<Body>   bodies;
    Surface beyond = Surface::GREEN;          ///< Besides roads and pavements
    float   lane = 0;                         ///< Width of a lane with lines, 0 = none
    int     lanes_left = 0, lanes_right = 0;  ///< Lanes beside ours
    bool    solid_right = true, solid_left = false;
    float   offset = 0;                       ///< Middle of our lane beside the course
    bool    edges = true;
    bool    ground = true;
    float   sight = 1;                        ///< Certainty of everything, 0..1
    float   wrong = 0;                        ///< Share of wrong or missing cells and things, new in every look
    float   shake = 0;                        ///< Error of the places from look to look [m]
    Alert   alert;
    uint32_t lead = 0;

    StreetMaker& thing(ThingKind kind, float along, float beside, float width, float height, float depth = 0.3f, float bottom = 0, float turn = 0, float confidence = 0.95f) {
        Thing t;
        const Vec3 p = way_.at(along, beside);
        t.id = static_cast<uint32_t>(things.size()) + 1;
        t.kind = kind;
        t.x = p.x; t.y = p.y; t.heading = p.z + turn;
        // As the map gives them: a house lies to the right of its wall's direction, the face of a sign or light looks along its heading.
        if ((kind == ThingKind::BUILDING && beside < 0) || kind == ThingKind::SIGN || kind == ThingKind::TRAFFIC_LIGHT) t.heading += 3.1415927f;
        t.width = width; t.height = height; t.depth = depth; t.bottom = bottom;
        t.confidence = confidence;
        things.push_back(t);
        return *this;
    }
    StreetMaker& light(float along, float beside, LightColour colour, bool ours, float bottom = 2.4f, int arrow = 0, float turn = 0) {
        thing(ThingKind::TRAFFIC_LIGHT, along, beside, 0.3f, bottom + 0.95f, 0.2f, bottom, turn);
        things.back().colour = colour;
        things.back().ours = ours;
        things.back().arrow = static_cast<int8_t>(arrow);
        return *this;
    }
    /// `heading` relative to the road there.
    StreetMaker& body(ObjClass cls, float along, float beside, float heading, float speed = 0, bool knows = true) {
        static constexpr float kSize[][3] = {{4.5f, 1.84f, 1.50f}, {10.0f, 2.5f, 3.6f}, {11.5f, 2.5f, 3.1f}, {2.2f, 0.82f, 1.65f}, {1.8f, 0.62f, 1.75f}, {0.5f, 0.56f, 1.75f}};
        const float* k = kSize[static_cast<size_t>(cls)];
        const Vec3 p = way_.at(along, beside);
        bodies.push_back({cls, p.x, p.y, p.z + heading, speed, knows, k[0], k[1], k[2]});
        return *this;
    }
    StreetMaker& patch(Surface surface, float along, float beside, float length, float width, float turn = 0) {
        const Vec3 p = way_.at(along, beside);
        patches.push_back({{p.x, p.y, p.z + turn, 0, 0}, 0.5f * length, 0.5f * width, surface});
        return *this;
    }

    /// The street at time `t`; the own car is at the beginning of the course at 10 s.
    LiveState at(Time t) const {
        const Vec3 car = way_.at(speed_ * static_cast<float>(t - 10.0), offset);
        LiveState s;
        s.t = t;
        s.ego.speed = speed_;
        s.ego.speed_sigma = 0.2f;
        s.ego.yaw_rate = speed_ * way_.curvature;
        s.pose.progress = 1;
        s.pose.valid = true;
        s.alert = alert;
        addLines(s);
        addBodies(s, car, t);
        s.lead_id = lead;
        // The newest look is up to a fifth of a second old and took a tenth to compute.
        const double looked = std::floor((t - 0.1) * 5.0) / 5.0;
        s.around = surroundings(looked);
        return s;
    }

private:
    static Vec3 inCar(const Vec3& car, float x, float y, float heading) {
        const float c = std::cos(car.z), n = std::sin(car.z), dx = x - car.x, dy = y - car.y;
        return {c * dx + n * dy, c * dy - n * dx, std::remainder(heading - car.z, 6.2831853f)};
    }

    void addLines(LiveState& s) const {
        s.lanes.curvature = way_.curvature;
        if (lane <= 0) return;
        const auto line = [&](float side, bool dashed) {
            LaneLine l;
            l.c0 = side * lane;
            l.c2 = 0.5f * way_.curvature;
            l.x_begin = 5; l.x_end = 55;
            l.confidence = 0.95f;
            l.dashed = dashed;
            return l;
        };
        s.lanes.width = lane;
        s.lanes.valid = true;
        s.lanes.left  = line(-0.5f, !solid_left);
        s.lanes.right = line(0.5f, !solid_right);
        if (lanes_left)  s.lanes.left2  = line(-1.5f, lanes_left > 1);
        if (lanes_right) s.lanes.right2 = line(1.5f, lanes_right > 1);
    }

    void addBodies(LiveState& s, const Vec3& car, Time t) const {
        uint32_t id = 0;
        for (const Body& b : bodies) {
            const float way = b.speed * static_cast<float>(t - 10.0);
            const Vec3 p = inCar(car, b.x + way * std::cos(b.heading), b.y + way * std::sin(b.heading), b.heading);
            Track o;
            o.id = ++id;
            o.cls = b.cls;
            const float cs = std::cos(p.z), sn = std::sin(p.z);
            o.x = p.x - 0.5f * (b.length * std::fabs(cs) + b.width * std::fabs(sn)) - 1.70f;
            o.y = p.y - 0.5f * b.length * sn * std::fabs(cs);
            if (o.x < -4 || o.x > 110) continue;
            const float yaw = s.ego.yaw_rate;
            o.vx = b.speed * cs - speed_ + yaw * p.y;
            o.vy = b.speed * sn - yaw * p.x;
            o.length = b.length; o.width = b.width; o.height = b.height;
            o.age = 5; o.score = 0.9f; o.sigma_x = 0.03f * o.x;
            o.reliable = true;
            if (b.knows_heading) { o.heading = p.z; o.heading_sigma = 0.15f; }
            s.tracks.push_back(o);
        }
        std::sort(s.tracks.begin(), s.tracks.end(), [](const Track& a, const Track& b) { return a.x < b.x; });
    }

    Surface surfaceAt(float x, float y) const {
        for (const Thing& b : things) if (b.kind == ThingKind::BUILDING) {
            const float c = std::cos(b.heading), n = std::sin(b.heading), u = c * (x - b.x) + n * (y - b.y), v = c * (y - b.y) - n * (x - b.x);
            if (std::fabs(u) < 0.5f * b.width && v > 0 && v < b.depth) return Surface::BUILDING;
        }
        float road = 1e3f, walk = 1e3f;
        for (const StreetRoad& r : roads) {
            float s = 0, off = 0;
            r.course.place(x, y, s, off);
            const float past = std::max(r.begin - s, s - r.end);
            const float d = std::max(std::fabs(off) - r.half, past);
            // Corners between roads are round, as kerbs are.
            const float k = 7.0f, h = std::max(k - std::fabs(road - d), 0.0f) / k;
            road = std::min(road, d) - 0.25f * h * h * k;
            const float w = std::max(std::fabs(off) - r.half - (off < 0 ? r.walk_left : r.walk_right), past);
            if ((off < 0 ? r.walk_left : r.walk_right) > 0) walk = std::min(walk, w);
        }
        if (road < 0) {
            for (const Patch& p : patches) {
                const float c = std::cos(p.middle.heading), n = std::sin(p.middle.heading), dx = x - p.middle.x, dy = y - p.middle.y;
                if (std::fabs(c * dx + n * dy) < p.half_length && std::fabs(c * dy - n * dx) < p.half_width && p.surface != Surface::SIDEWALK) return p.surface;
            }
            return Surface::ROAD;
        }
        for (const Patch& p : patches) if (p.surface == Surface::SIDEWALK) {
            const float c = std::cos(p.middle.heading), n = std::sin(p.middle.heading), dx = x - p.middle.x, dy = y - p.middle.y;
            if (std::fabs(c * dx + n * dy) < p.half_length && std::fabs(c * dy - n * dx) < p.half_width) return Surface::SIDEWALK;
        }
        return walk < 0 ? Surface::SIDEWALK : beyond;
    }

    std::shared_ptr<const Surroundings> surroundings(Time t) const {
        const uint32_t look = static_cast<uint32_t>(std::lround(t * 5.0));
        if (last_ && last_look_ == look) return last_;
        const Vec3 car = way_.at(speed_ * static_cast<float>(t - 10.0), offset);
        std::mt19937 random(look);
        std::uniform_real_distribution<float> unit(0, 1);
        std::normal_distribution<float> error(0, 1);
        auto s = std::make_shared<Surroundings>();
        s->t = t;
        if (ground) {
            auto g = std::make_shared<GroundMap>();
            // The field keeps the direction of the street and moves on by whole cells.
            g->rows = 250; g->columns = 125;
            const float c = g->cell;
            const float x0 = c * std::floor((car.x - 20.0f) / c), y0 = c * std::floor((car.y - 25.0f) / c);
            const Vec3 corner = inCar(car, x0, y0, 0);
            g->x = corner.x + shake * 0.3f * error(random);
            g->y = corner.y + shake * 0.3f * error(random);
            g->heading = corner.z;
            g->version = look;
            for (int r = 0; r < g->rows; ++r) for (int k = 0; k < g->columns; ++k) {
                const float x = x0 + (static_cast<float>(r) + 0.5f) * c, y = y0 + (static_cast<float>(k) + 0.5f) * c;
                const Vec3 p = inCar(car, x, y, 0);
                // Seen from as near as the opening angle of the camera allowed.
                const float nearest_look = std::max(p.x, 1.4f * std::fabs(p.y));
                Surface what = surfaceAt(x, y);
                float sure = sight * std::clamp(1.05f - nearest_look / 75.0f, 0.0f, 0.95f);
                if (hiddenByHouse(car, x, y)) sure = 0;
                if (wrong > 0) {
                    // Whole patches are wrong together, single cells as well.
                    const float wave = std::sin(0.9f * x + static_cast<float>(look % 7)) * std::sin(0.8f * y + static_cast<float>(look % 5));
                    if (unit(random) < 0.35f * wrong) what = static_cast<Surface>(random() % static_cast<unsigned>(Surface::COUNT));
                    if (wave > 1.0f - 0.45f * wrong) what = Surface::SIDEWALK;
                    if (wave < -1.0f + 0.45f * wrong) sure = 0;
                }
                g->surface.push_back(static_cast<uint8_t>(sure > 0 ? what : Surface::OTHER));
                g->sure.push_back(static_cast<uint8_t>(255.0f * sure));
            }
            s->ground = g;
        }
        for (const Thing& in : things) {
            Thing o = in;
            const Vec3 p = inCar(car, in.x, in.y, in.heading);
            if (p.x < -15 || p.x > 95 || unit(random) < 0.5f * wrong) continue;
            o.x = p.x + shake * error(random); o.y = p.y + 0.4f * shake * error(random); o.heading = p.z;
            o.confidence *= sight * std::clamp(1.25f - std::max(p.x, 0.0f) / 110.0f, 0.0f, 1.0f);
            s->things.push_back(o);
        }
        for (const RoadArm& in : arms) {
            RoadArm o = in;
            const Vec3 on = way_.at(in.x, in.y), p = inCar(car, on.x, on.y, on.z + in.heading);
            o.x = p.x; o.y = p.y; o.heading = p.z;
            if (o.x > -10 && o.x < 70) s->arms.push_back(o);
        }
        if (edges && !roads.empty()) { addEdge(s->left, car, -1); addEdge(s->right, car, 1); }
        last_ = s;
        last_look_ = look;
        return s;
    }

    bool hiddenByHouse(const Vec3& car, float x, float y) const {
        // Coarse steps are enough: only the inner yards have to be missing.
        for (int i = 1; i < 14; ++i) {
            const float t = static_cast<float>(i) / 14.0f;
            for (const Thing& b : things) if (b.kind == ThingKind::BUILDING) {
                const float px = car.x + t * (x - car.x), py = car.y + t * (y - car.y);
                const float c = std::cos(b.heading), n = std::sin(b.heading), u = c * (px - b.x) + n * (py - b.y), v = std::fabs(c * (py - b.y) - n * (px - b.x));
                const bool beyond_wall = (c * (car.y - b.y) - n * (car.x - b.x)) * (c * (py - b.y) - n * (px - b.x)) < 0;
                if (std::fabs(u) < 0.5f * b.width && beyond_wall && v < b.depth) return true;
            }
        }
        return false;
    }

    void addEdge(RoadEdge& e, const Vec3& car, float side) const {
        const StreetRoad& r = roads[0];
        float s0 = 0, off = 0;
        r.course.place(car.x, car.y, s0, off);
        e.kind = (side < 0 ? r.walk_left : r.walk_right) > 0 ? EdgeKind::KERB : EdgeKind::GREEN;
        e.confidence = 0.9f * sight;
        const float first = 2.0f * std::ceil((s0 - 8.0f) / 2.0f);
        for (float s = first; s < s0 + 62.0f && s < r.end; s += 2.0f) {
            const Vec3 on = r.course.at(s, side * r.half), p = inCar(car, on.x, on.y, 0);
            e.points.push_back({p.x, p.y, 0.05f + 0.006f * std::max(p.x, 0.0f)});
            bool open = false;
            for (size_t k = 1; k < roads.size(); ++k) {
                float a = 0, b = 0;
                const Vec3 next = r.course.at(s + 1.0f, side * (r.half + 0.5f));
                roads[k].course.place(next.x, next.y, a, b);
                open = open || (std::fabs(b) < roads[k].half + 2.6f && a > roads[k].begin - 1.0f && a < roads[k].end + 1.0f);
            }
            e.open.push_back(open);
        }
    }

    Course way_;
    float  speed_;
    mutable std::shared_ptr<const Surroundings> last_;
    mutable uint32_t last_look_ = 0;
};

inline const std::vector<std::string>& streetNames() {
    static const std::vector<std::string> names = {"junction", "junction-green", "junction-alert", "side-roads", "village", "autobahn", "country", "t-junction",
                                                   "no-colour", "poor", "far-lights", "only-edges"};
    return names;
}

inline StreetMaker streetNamed(const std::string& name) {
    using K = ThingKind;
    using C = ObjClass;
    constexpr float kQuarter = 1.5707963f;
    const auto cross = [](float x, float half, float walk) { StreetRoad r; r.course = {x, 0, kQuarter, 0, 0}; r.half = half; r.walk_left = r.walk_right = walk; return r; };
    const auto along = [](Course c, float half, float left, float right) { StreetRoad r; r.course = c; r.half = half; r.walk_left = left; r.walk_right = right; return r; };

    if (name == "junction" || name == "junction-green" || name == "junction-alert" || name == "no-colour" || name == "poor" || name == "far-lights") {
        const float d = name == "far-lights" ? 28.0f : 0.0f;                 // further away
        StreetMaker m(name == "junction" ? 5.0f : 9.0f, {0, 0, 0, 0, 0});
        m.roads = {along({0, -1.6f, 0, 0, 0}, 3.4f, 2.6f, 2.6f), cross(30 + d, 3.6f, 2.6f)};
        m.lane = 3.2f;
        m.solid_right = true;
        const bool green = name == "junction-green" || name == "junction-alert";
        const LightColour ours = name == "no-colour" ? LightColour::UNKNOWN : green ? LightColour::GREEN : LightColour::RED;
        const LightColour theirs = name == "no-colour" ? LightColour::UNKNOWN : green ? LightColour::RED : LightColour::GREEN;
        m.patch(Surface::CROSSING, 22.5f + d, -1.6f, 3.0f, 6.8f).patch(Surface::MARKING, 19.6f + d, 0.0f, 0.5f, 3.2f);
        m.patch(Surface::CROSSING, 30 + d, 7.6f, 7.2f, 3.0f).patch(Surface::MARKING, 14.0f + d, 0.1f, 4.0f, 0.4f);
        m.light(20.2f + d, 2.5f, ours, true).light(20.2f + d, -5.8f, ours, false).light(36.8f + d, 2.6f, theirs, false, 2.4f, 0, kQuarter).light(36.0f + d, -5.8f, LightColour::UNKNOWN, false, 2.4f, 0, 2 * kQuarter);
        m.light(20.2f + d, 0.0f, ours, true, 5.4f);
        m.thing(K::BUILDING, 6 + d, 4.6f, 26, 12, 11).thing(K::BUILDING, 50 + d, 4.6f, 22, 15, 12).thing(K::BUILDING, 4 + d, -8.0f, 30, 14, 12).thing(K::BUILDING, 52 + d, -8.0f, 26, 11, 10);
        m.thing(K::STREET_LAMP, 8 + d, 2.9f, 0.2f, 8).thing(K::STREET_LAMP, 44 + d, 2.9f, 0.2f, 8).thing(K::STREET_LAMP, 40 + d, -5.9f, 0.2f, 8);
        m.thing(K::SIGN, 15.5f + d, 2.6f, 0.6f, 2.9f, 0.1f, 2.3f).thing(K::SIGN, 38.6f + d, 3.0f, 0.7f, 2.8f, 0.1f, 2.1f);
        m.body(C::CAR, 29.0f + d, -7.5f, kQuarter, 7).body(C::CAR, 41.5f + d, -3.3f, 2 * kQuarter).body(C::PERSON, 22.3f + d, -4.2f, kQuarter, 1.2f).body(C::PERSON, 21.6f + d, 3.4f, -kQuarter);
        m.body(C::CAR, 31.0f + d, 13.0f, -kQuarter, 0);
        if (name == "junction-green") m.body(C::CAR, 14, 0, 0, 8.5f), m.lead = 6;
        if (name == "junction-alert") {
            m.body(C::CAR, 17.5f, 0, 0, 2.0f);
            m.lead = 6;
            m.alert.kind = AlertKind::CLOSING_IN; m.alert.level = AlertLevel::CRITICAL; m.alert.track = 6; m.alert.serial = 1;
        }
        if (name == "poor") { m.wrong = 0.55f; m.sight = 0.75f; m.shake = 0.35f; }
        return m;
    }
    if (name == "side-roads") {
        StreetMaker m(8, {0, 0, 0, 0, 0});
        StreetRoad right = cross(17, 2.7f, 1.8f), left = cross(38, 2.9f, 1.8f);
        right.begin = 0; left.end = 0;
        m.roads = {along({0, -1.5f, 0, 0, 0}, 3.0f, 2.0f, 2.0f), right, left};
        m.thing(K::BUILDING, 1, 5.0f, 20, 8, 9).thing(K::BUILDING, 31, 5.2f, 16, 7, 9).thing(K::BUILDING, 52, 5.0f, 20, 9, 9);
        m.thing(K::BUILDING, 14, -8.0f, 34, 9, 10).thing(K::BUILDING, 57, -7.6f, 26, 8, 10);
        m.thing(K::TREE, 24.5f, 3.0f, 3.2f, 6.5f, 3, 2.2f).thing(K::TREE, 33, -6.0f, 3.6f, 7.0f, 3, 2.4f).thing(K::TREE, 46, 2.9f, 3.4f, 6.8f, 3, 2.2f);
        m.thing(K::STREET_LAMP, 11, -5.4f, 0.2f, 6).thing(K::STREET_LAMP, 34, 2.4f, 0.2f, 6).thing(K::SIGN, 21.6f, 2.1f, 0.6f, 2.6f, 0.1f, 2.0f);
        for (const float x : {5.0f, 11.0f, 22.0f, 27.5f, 48.0f}) m.body(C::CAR, x, -3.5f, x > 20 ? 0.0f : 3.1416f);
        m.body(C::CAR, 17.6f, 8.5f, -kQuarter, 0).body(C::BICYCLE, 13, 0.7f, 0.05f, 5).body(C::PERSON, 26, 2.9f, 3.1416f, 1.2f).body(C::PERSON, 36.5f, -6.2f, 0.3f);
        return m;
    }
    if (name == "village") {
        StreetMaker m(10, {0, 0, 0.0f, 0.011f, 0});
        m.roads = {along({0, 0, 0, 0.011f, 0}, 2.9f, 1.4f, 0)};
        m.offset = 1.2f;
        m.thing(K::BUILDING, 12, -6.0f, 13, 7.5f, 9).thing(K::BUILDING, 27, -5.4f, 11, 6.5f, 8).thing(K::BUILDING, 41, -6.2f, 14, 8, 9).thing(K::BUILDING, 22, 5.2f, 12, 7, 8).thing(K::BUILDING, 50, 6.4f, 13, 7.5f, 9);
        m.thing(K::TREE, 8, 6.2f, 4.5f, 8, 4, 2.2f).thing(K::TREE, 34, 6.4f, 5.4f, 9.5f, 4, 2.4f).thing(K::TREE, 60, -6.5f, 5, 9, 4, 2.4f).thing(K::TREE, 39.5f, 5.2f, 1.8f, 1.6f, 2, 0.1f);
        m.thing(K::POLE, 19, -4.6f, 0.2f, 7).thing(K::POLE, 45, -4.6f, 0.2f, 7).thing(K::SIGN, 31, 3.7f, 0.7f, 2.9f, 0.1f, 2.1f);
        m.body(C::CAR, 34, -1.3f, 3.1416f, 9).body(C::PERSON, 15, -3.6f, 0.1f, 1.3f);
        return m;
    }
    if (name == "autobahn") {
        StreetMaker m(36, {0, 0, 0, 0.0008f, 0});
        m.roads = {along({0, 0, 0, 0.0008f, 0}, 7.9f, 0, 0)};
        m.lane = 3.75f; m.lanes_left = 1; m.lanes_right = 1; m.solid_right = false;
        m.thing(K::BARRIER, 20, -8.6f, 80, 0.85f, 0.35f).thing(K::BARRIER, 100, -8.6f, 80, 0.85f, 0.35f).thing(K::BARRIER, 25, 9.0f, 90, 0.8f, 0.3f);
        for (int i = 0; i < 9; ++i) m.thing(K::TREE, 6.0f + 11.0f * static_cast<float>(i), 15.0f + 2.0f * static_cast<float>(i % 3), 6.0f + static_cast<float>(i % 4), 8.0f + static_cast<float>(i % 3), 6, 0.3f);
        m.thing(K::SIGN, 48, 11.0f, 2.4f, 5.6f, 0.2f, 2.8f);
        m.body(C::CAR, 45, 0, 0, 35).body(C::TRUCK, 38, 3.75f, 0, 25).body(C::CAR, 22, -3.75f, 0, 41);
        m.lead = 1;
        return m;
    }
    if (name == "country") {
        StreetMaker m(24, {0, 0, 0, -0.0042f, 0});
        m.roads = {along({0, -1.75f, 0, -0.0042f, 0}, 3.6f, 0, 0)};
        m.lane = 3.45f; m.solid_right = true;
        for (int i = 0; i < 9; ++i) {
            if (i != 2)                           // here the farm track begins
                m.thing(K::TREE, 7.0f + 10.0f * static_cast<float>(i), 5.4f, 5.0f + 0.6f * static_cast<float>(i % 3), 10.0f + static_cast<float>(i % 2), 5, 3.0f);
            m.thing(K::TREE, 12.0f + 10.0f * static_cast<float>(i), -9.2f, 5.4f, 10.5f, 5, 3.0f);
        }
        m.arms = {{26, 1.9f, kQuarter, 4.0f, 0.8f}};
        m.thing(K::SIGN, 21, 3.4f, 0.6f, 2.4f, 0.1f, 1.8f);
        m.body(C::CAR, 38, 0, 0, 23).body(C::TRUCK, 52, -3.5f, 3.1416f, 21);
        m.lead = 1;
        return m;
    }
    if (name == "t-junction") {              // T-junction: our road ends at another one
        StreetMaker m(6, {0, 0, 0, 0, 0});
        StreetRoad own = along({0, -1.6f, 0, 0, 0}, 3.3f, 2.2f, 2.2f);
        own.end = 31;
        m.roads = {own, cross(28, 3.4f, 2.2f)};
        m.patch(Surface::MARKING, 21.0f, 0.0f, 0.5f, 3.2f).patch(Surface::SIDEWALK, 9, 6.0f, 14, 5.0f);
        m.thing(K::BUILDING, 34.5f, -2, 40, 10, 11, 0, kQuarter).thing(K::BUILDING, 6, -9, 26, 9, 10);
        m.thing(K::BARRIER, 12, 9.2f, 16, 1.6f, 0.3f).thing(K::TREE, 22, 4.4f, 3.4f, 6.5f, 3, 2.3f).thing(K::SIGN, 20.4f, 2.5f, 0.9f, 2.9f, 0.1f, 2.1f);
        m.body(C::BUS, 26.4f, -14, kQuarter, 6).body(C::CAR, 6.5f, 6.0f, kQuarter).body(C::CAR, 9.5f, 6.0f, -kQuarter).body(C::CAR, 14.5f, 6.2f, kQuarter).body(C::MOTORCYCLE, 29.6f, 9, -kQuarter, 5);
        return m;
    }
    if (name == "only-edges") {                   // small road without lines, nothing else known
        StreetMaker m(13, {0, 0, 0, -0.006f, 0});
        m.roads = {along({0, 0, 0, -0.006f, 0}, 2.6f, 0, 0)};
        m.offset = 1.1f;
        m.ground = false;
        return m;
    }
    return StreetMaker(0, {});
}

inline bool isStreet(const std::string& name) { return std::find(streetNames().begin(), streetNames().end(), name) != streetNames().end(); }

} // namespace miles::view

#endif // MILES_TOOLS_VIEW_STREETS_HPP
