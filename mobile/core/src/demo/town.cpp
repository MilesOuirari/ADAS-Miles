#include "town.hpp"
#include "world/RoadMath.hpp"
#include "world/TrafficRoute.hpp"
#include <algorithm>
#include <cmath>

namespace miles::demo {
namespace {

constexpr float  kSlot       = 18.0f;       ///< One house or side road [m]
constexpr float  kPost       = 12.0f;       ///< Trees and lamps stand this far apart [m]
constexpr float  kPavement   = 4.0f;
constexpr float  kSideHalf   = 3.0f;        ///< Half width of a side road [m]
constexpr float  kCrossFrom  = 6.0f, kCrossTo = 20.0f;     ///< Crossing road behind a stop line, as in the simulator [m]
constexpr float  kTaper      = 40.0f;       ///< The road gets narrow or wide on this length [m]
constexpr float  kAhead      = 80.0f, kBehind = 20.0f;     ///< Of what is shown [m]
constexpr float  kCell       = 0.4f;
constexpr int    kRows = 215, kColumns = 130, kRowsBehind = 35;
constexpr double kNewField   = 0.26;        ///< Turned this far the field is laid anew [rad]
constexpr float  kAppear     = 1.0f;        ///< What stands at a new road comes into view in this time [s]
constexpr float  kPi         = 3.14159265f;

float smooth(float u) { u = std::clamp(u, 0.0f, 1.0f); return u * u * (3 - 2 * u); }
float mix(float a, float b, float t) { return a + (b - a) * t; }
int   slotOf(float s, float size) { return static_cast<int>(std::floor(s / size)); }
float part(uint32_t dice, int shift) { return static_cast<float>((dice >> shift) & 255) / 255.0f; }      // 0..1

/// Point of the still axes as seen from the car.
void toCar(const Place& at, double u, double v, float& x, float& y) {
    const double c = std::cos(at.turned), s = std::sin(at.turned);
    x = static_cast<float>(c * (u - at.u) + s * (v - at.v));
    y = static_cast<float>(c * (v - at.v) - s * (u - at.u));
}

LightColour colourOf(adas::TrafficLightState s) {
    switch (s) {
        case adas::TrafficLightState::RED:    return LightColour::RED;
        case adas::TrafficLightState::YELLOW: return LightColour::YELLOW;
        case adas::TrafficLightState::GREEN:  break;
    }
    return LightColour::GREEN;
}

/// Slip road that leads to the lane of an on-ramp?
bool onRamp(const adas::OnRamp& k, float s, float d, float room) {
    return s > k.start_s - adas::kRampReach && s < k.start_s && std::fabs(d - adas::traffic::Ramp::centre(k.start_s, s)) < 0.5f * adas::kLaneWidth + room;
}

} // namespace

// ─── Roads ─────────────────────────────────────────────────────────────────

Town::Spot Town::spot(const Strip& r, float s, float d) {
    // The simulator's plane has x to the right and y ahead.
    const adas::PlanePose p = adas::roadToPlane(r.road, s, d);
    const double c = std::cos(r.turn), n = std::sin(r.turn), ahead = static_cast<double>(p.y), right = static_cast<double>(p.x);
    return {r.u + c * ahead - n * right, r.v + n * ahead + c * right, r.turn + static_cast<double>(p.heading)};
}

/// Way along the road and distance beside it. False beyond its ends. `hint` = sample near it, kept for the next question.
bool Town::find(const Strip& r, double u, double v, size_t& hint, float& s, float& d) {
    if (r.road.count < 2) return false;
    const double c = std::cos(r.turn), n = std::sin(r.turn);
    const float ahead = static_cast<float>(c * (u - r.u) + n * (v - r.v)), right = static_cast<float>(c * (v - r.v) - n * (u - r.u));
    hint = std::min(hint, r.road.count - 1);
    for (int i = 0; i < 300; ++i) {
        const adas::RoadSample& p = r.road.samples[hint];
        const float sn = std::sin(p.heading), cs = std::cos(p.heading), dx = right - p.x, dy = ahead - p.y;
        const float along = dx * sn + dy * cs;
        if (std::fabs(along) <= 0.5f * adas::kRoadSampleStep + 0.01f || i == 299) {
            s = p.s + along;
            d = dx * cs - dy * sn;
            return s >= r.begin && s < r.end;
        }
        const int step = std::max(1, static_cast<int>(std::fabs(along) / adas::kRoadSampleStep * 0.8f));
        const int next = static_cast<int>(hint) + (along > 0 ? step : -step), last = static_cast<int>(r.road.count) - 1;
        const int inside = std::clamp(next, 0, last);
        if (inside == static_cast<int>(hint)) return false;
        hint = static_cast<size_t>(inside);
    }
    return false;
}

void Town::note(Strip& r, const adas::RoadFeatures& f) {
    for (size_t i = 0; i < f.intersection_count; ++i) {
        const adas::Intersection& in = f.intersections[i];
        const auto known = std::find_if(r.junctions.begin(), r.junctions.end(), [&](const Junction& j) { return std::fabs(j.line - in.stop_line_s) < 1; });
        if (known == r.junctions.end()) r.junctions.push_back({in.stop_line_s, in.state});
        else known->state = in.state;
    }
    for (size_t i = 0; i < f.crosswalk_count; ++i) {
        const float s = f.crosswalks[i].s;
        if (std::none_of(r.crosswalks.begin(), r.crosswalks.end(), [&](float k) { return std::fabs(k - s) < 1; })) r.crosswalks.push_back(s);
    }
    for (size_t i = 0; i < f.ramp_count; ++i) {
        const adas::OnRamp& in = f.ramps[i];
        if (std::none_of(r.ramps.begin(), r.ramps.end(), [&](const adas::OnRamp& k) { return std::fabs(k.start_s - in.start_s) < 1; })) r.ramps.push_back(in);
    }
    for (size_t i = 0; i < f.sign_count; ++i) {
        const adas::SpeedSign& in = f.signs[i];
        if (std::none_of(r.signs.begin(), r.signs.end(), [&](const adas::SpeedSign& k) { return std::fabs(k.s - in.s) < 1; })) r.signs.push_back(in);
    }
}

void Town::layRoad(const adas::RoadGeometry& road, const adas::RoadFeatures& features, Land land, float s, float d, float slip, const Place& at) {
    Strip r;
    r.number = ++roads_;
    r.land = land;
    r.road = road;
    note(r, features);
    const adas::PlanePose p = adas::roadToPlane(road, s, d);
    r.turn = at.turned - static_cast<double>(p.heading + slip);
    const double c = std::cos(r.turn), n = std::sin(r.turn), ahead = static_cast<double>(p.y), right = static_cast<double>(p.x);
    r.u = at.u - (c * ahead - n * right);
    r.v = at.v - (n * ahead + c * right);
    r.begin = strips_.empty() ? s - 100 : s;
    r.since = strips_.empty() ? -10 : now_;
    strips_.push_back(std::move(r));
    if (strips_.size() > 3) strips_.erase(strips_.begin());
    laid_ = false;
}

void Town::layLink(const std::vector<Place>& points, float length, float from, float to) {
    if (points.size() < 2) return;
    Strip r;
    r.number = ++roads_;
    r.link = true;
    r.from = from;
    r.to = to;
    const Place& first = points.front();
    r.u = first.u; r.v = first.v; r.turn = first.turned;
    r.road.count = std::min(points.size(), adas::kMaxRoadSamples);
    for (size_t i = 0; i < r.road.count; ++i) {
        adas::RoadSample& p = r.road.samples[i];
        p.s = adas::kRoadSampleStep * static_cast<float>(i);
        toCar(first, points[i].u, points[i].v, p.y, p.x);
        p.heading = static_cast<float>(points[i].turned - first.turned);
        p.curvature = 0;
    }
    r.begin = 0;
    r.end = std::min(length, r.road.samples[r.road.count - 1].s);
    r.since = now_;
    strips_.push_back(std::move(r));
    laid_ = false;
}

void Town::endRoad(float s) {
    if (!strips_.empty()) strips_.back().end = s;
}

void Town::follow(const adas::RoadGeometry& road, const adas::RoadFeatures& features) {
    if (strips_.empty() || strips_.back().link) return;
    strips_.back().road = road;
    note(strips_.back(), features);
}

Place Town::place(float s, float d, float slip) const {
    if (strips_.empty()) return {};
    const Spot p = spot(strips_.back(), s, d);
    return {p.u, p.v, p.turned + static_cast<double>(slip)};
}

float Town::edge(const Strip& r, float s, int side) {
    const float wide = static_cast<float>(side) * adas::kRoadHalfWidth;
    if (!r.link) {
        float extra = 0;                     // lane of an on-ramp
        if (side > 0) for (const adas::OnRamp& k : r.ramps) extra = std::max(extra, smooth((s - k.start_s) / kTaper + 1) * smooth((k.end_s - s) / kTaper + 1));
        return wide + extra * adas::kLaneWidth;
    }
    const float narrow = side < 0 ? -2.6f : 3.2f, taper = std::min(kTaper, 0.4f * r.end);
    const float begins = 1 - smooth(s / taper), ends = smooth((s - r.end) / taper + 1);
    return mix(mix(narrow, wide - r.from, begins), wide - r.to, ends);
}

// ─── What is where ─────────────────────────────────────────────────────────

uint32_t Town::dice(const Strip& r, int slot, int side, uint32_t what) const {
    uint32_t h = seed_ * 374761393u + r.number * 668265263u + static_cast<uint32_t>(slot * 2 + (side > 0)) * 2246822519u + what * 3266489917u;
    h = (h ^ (h >> 15)) * 2654435761u;
    h = (h ^ (h >> 13)) * 3266489917u;
    return h ^ (h >> 16);
}

bool Town::mouth(const Strip& r, float s, float room) {
    return std::any_of(r.junctions.begin(), r.junctions.end(), [&](const Junction& j) { return s > j.line + kCrossFrom - room && s < j.line + kCrossTo + room; });
}

bool Town::sideRoad(const Strip& r, int slot, int side) const {
    if (r.land == Land::MOTORWAY || r.link || dice(r, slot, side, 1) % (r.land == Land::TOWN ? 6 : 17)) return false;
    const float middle = (static_cast<float>(slot) + 0.5f) * kSlot;
    return !mouth(r, middle, 28) && std::none_of(r.crosswalks.begin(), r.crosswalks.end(), [&](float s) { return std::fabs(s - middle) < 14; });
}

float Town::house(const Strip& r, int slot, int side) const {
    if (r.land != Land::TOWN || sideRoad(r, slot, side)) return 0;
    const uint32_t h = dice(r, slot, side, 2);
    const float width = 13.0f + 4.5f * part(h, 0), middle = (static_cast<float>(slot) + 0.5f) * kSlot;
    if (h % 9 == 0 || mouth(r, middle, 0.5f * width + kPavement)) return 0;
    return middle - 0.5f * width < r.begin || middle + 0.5f * width > r.end ? 0 : width;
}

Surface Town::surface(const Strip& r, float s, float d) const {
    const int   side = d < 0 ? -1 : 1;
    const float out = std::fabs(d) - std::fabs(edge(r, s, side));         // beyond the edge of the road
    const bool  town = r.land == Land::TOWN && !r.link;
    if (out < 0) {
        for (float k : r.crosswalks) if (std::fabs(s - k) < 2) return Surface::CROSSING;
        for (const Junction& j : r.junctions) if (std::fabs(s - j.line) < 0.3f) return Surface::MARKING;
        return Surface::ROAD;
    }
    // Roads that cross or leave, with round corners.
    const auto corner = [&](float beyond) { const float a = kPavement - out, b = kPavement - beyond; return out < kPavement && beyond < kPavement && a * a + b * b > kPavement * kPavement; };
    float walk = town ? kPavement - out : -1;
    for (const Junction& j : r.junctions) {
        const float beyond = std::max(j.line + kCrossFrom - s, s - j.line - kCrossTo);
        if (beyond < 0 || corner(beyond)) return Surface::ROAD;
        walk = std::max(walk, kPavement - beyond);
    }
    const int slot = slotOf(s, kSlot);
    if (out < 40 && sideRoad(r, slot, side)) {
        const float beyond = std::fabs(s - (static_cast<float>(slot) + 0.5f) * kSlot) - kSideHalf;
        if (beyond < 0 || corner(beyond)) return Surface::ROAD;
        if (town) walk = std::max(walk, 0.5f * kPavement - beyond);
    }
    if (side > 0) for (const adas::OnRamp& k : r.ramps) if (onRamp(k, s, d, 0.4f)) return Surface::ROAD;
    if (walk > 0) return Surface::SIDEWALK;
    if (town) {
        const float width = house(r, slot, side);
        if (std::fabs(s - (static_cast<float>(slot) + 0.5f) * kSlot) < 0.5f * width) return out < kPavement + 9 ? Surface::BUILDING : Surface::OTHER;
    }
    return out < 17 ? Surface::GREEN : Surface::OTHER;
}

void Town::ground(Surroundings& out, const Place& at) {
    const bool anew = !laid_ || std::fabs(at.turned - along_) > kNewField || field_.empty();
    const double c = std::cos(anew ? at.turned : along_), s = std::sin(anew ? at.turned : along_), cell = static_cast<double>(kCell);
    if (anew) {
        along_ = at.turned;
        corner_u_ = at.u - cell * (c * kRowsBehind - s * (0.5 * kColumns));
        corner_v_ = at.v - cell * (s * kRowsBehind + c * (0.5 * kColumns));
        laid_ = true;
    }
    // Moves by whole cells; only what comes into it is laid.
    const int rows = static_cast<int>(std::floor((c * (at.u - corner_u_) + s * (at.v - corner_v_)) / cell)) - kRowsBehind;
    const int columns = static_cast<int>(std::lround((c * (at.v - corner_v_) - s * (at.u - corner_u_)) / cell)) - kColumns / 2;
    corner_u_ += cell * (rows * c - columns * s);
    corner_v_ += cell * (rows * s + columns * c);
    std::vector<uint8_t> next(static_cast<size_t>(kRows) * kColumns);
    size_t hints[4] = {};
    for (int i = 0; i < kRows; ++i) for (int k = 0; k < kColumns; ++k) {
        uint8_t& here = next[static_cast<size_t>(i * kColumns + k)];
        const int row = i + rows, column = k + columns;
        if (!anew && row >= 0 && row < kRows && column >= 0 && column < kColumns) { here = field_[static_cast<size_t>(row * kColumns + column)]; continue; }
        const double u = corner_u_ + cell * ((i + 0.5) * c - (k + 0.5) * s), v = corner_v_ + cell * ((i + 0.5) * s + (k + 0.5) * c);
        here = static_cast<uint8_t>(Surface::OTHER);
        for (size_t n = strips_.size(); n-- > 0;) {
            float along = 0, beside = 0;
            if (!find(strips_[n], u, v, hints[std::min<size_t>(n, 3)], along, beside)) continue;
            here = static_cast<uint8_t>(surface(strips_[n], along, beside));
            if (here != static_cast<uint8_t>(Surface::OTHER)) break;
        }
    }
    field_ = std::move(next);

    auto g = std::make_shared<GroundMap>();
    g->cell = kCell; g->rows = kRows; g->columns = kColumns;
    toCar(at, corner_u_, corner_v_, g->x, g->y);
    g->heading = static_cast<float>(along_ - at.turned);
    g->version = newGroundVersion();
    g->surface = field_;
    g->sure.resize(field_.size());
    const float ch = std::cos(g->heading), sh = std::sin(g->heading);
    for (int i = 0; i < kRows; ++i) for (int k = 0; k < kColumns; ++k) {
        const size_t n = static_cast<size_t>(i * kColumns + k);
        const float a = kCell * (static_cast<float>(i) + 0.5f), b = kCell * (static_cast<float>(k) + 0.5f);
        const float x = g->x + ch * a - sh * b, y = g->y + sh * a + ch * b;
        const float nearest = std::max(x, 1.4f * std::fabs(y));              // a camera sees the sides only from further away
        g->sure[n] = field_[n] == static_cast<uint8_t>(Surface::OTHER) ? uint8_t{0} : static_cast<uint8_t>(255 * std::clamp(1.02f - nearest / 80, 0.05f, 0.95f));
    }
    out.ground = std::move(g);
}

void Town::things(Surroundings& out, const Strip& r, const Place& at) const {
    if (r.road.count < 2) return;
    // The part of the road that can be seen from here.
    size_t hint = r.road.count / 2;
    float here = 0, beside = 0;
    if (!find(r, at.u, at.v, hint, here, beside)) here = std::clamp(here, r.begin, r.end);
    const float from = std::max({here - kBehind - 15, r.begin, r.road.samples[0].s}), to = std::min({here + kAhead + 15, r.end, r.road.samples[r.road.count - 1].s});
    const float sight = 0.95f * std::clamp(static_cast<float>(now_ - r.since) / kAppear, 0.0f, 1.0f);
    const auto add = [&](ThingKind kind, uint32_t number, float s, float d, float turn, float width, float depth, float height, float bottom) -> Thing* {
        if (s < from || s > to) return nullptr;
        const Spot p = spot(r, s, d);
        Thing o;
        toCar(at, p.u, p.v, o.x, o.y);
        if (o.x < -kBehind || o.x > kAhead) return nullptr;
        o.id = (r.number & 0xfff) << 20 | static_cast<uint32_t>(kind) << 16 | (number & 0xffff);
        o.kind = kind;
        o.width = width; o.depth = depth; o.height = height; o.bottom = bottom;
        o.heading = static_cast<float>(std::remainder(p.turned + static_cast<double>(turn) - at.turned, 2 * static_cast<double>(kPi)));
        o.confidence = sight * std::clamp((kAhead + 4 - o.x) / 22, 0.0f, 1.0f);
        out.things.push_back(o);
        return &out.things.back();
    };
    const auto free = [&](float s, int side) {                  // for a tree or a post at the kerb
        if (mouth(r, s, kPavement + 1)) return false;
        const int slot = slotOf(s, kSlot);
        if (sideRoad(r, slot, side) && std::fabs(s - (static_cast<float>(slot) + 0.5f) * kSlot) < kSideHalf + 3) return false;
        return std::none_of(r.crosswalks.begin(), r.crosswalks.end(), [&](float k) { return std::fabs(k - s) < 4; });
    };
    const bool town = r.land == Land::TOWN && !r.link;

    for (int side : {-1, 1}) {
        const float sign = static_cast<float>(side);
        for (int slot = slotOf(from, kSlot); slot <= slotOf(to, kSlot); ++slot) {
            const uint32_t number = static_cast<uint32_t>(slot * 2 + (side > 0));
            const float middle = (static_cast<float>(slot) + 0.5f) * kSlot;
            if (const float width = house(r, slot, side); width > 0) {
                const uint32_t h = dice(r, slot, side, 3);
                add(ThingKind::BUILDING, number, middle, edge(r, middle, side) + sign * (kPavement + 0.2f), side > 0 ? 0 : kPi, width, 9 + 4 * part(h, 0), 6.5f + 3.1f * static_cast<float>(h % 4), 0);
            }
            if (middle > from && middle < to && sideRoad(r, slot, side)) {
                const Spot p = spot(r, middle, edge(r, middle, side));
                RoadArm a;
                toCar(at, p.u, p.v, a.x, a.y);
                a.heading = static_cast<float>(std::remainder(p.turned - at.turned, 2 * static_cast<double>(kPi))) + sign * 0.5f * kPi;
                a.width = 2 * kSideHalf;
                a.confidence = 0.9f * sight;
                if (a.x > -kBehind && a.x < 60) out.arms.push_back(a);
            }
            if (r.land == Land::MOTORWAY && side < 0) add(ThingKind::BARRIER, number, middle, edge(r, middle, side) - 0.8f, kPi, kSlot, 0.3f, 0.8f, 0);
        }
        for (int post = slotOf(from, kPost); post <= slotOf(to, kPost); ++post) {
            const uint32_t h = dice(r, post, side, 4), number = static_cast<uint32_t>(post * 2 + (side > 0));
            const float s = (static_cast<float>(post) + (town ? 0.5f : 0.2f + 0.6f * part(h, 8))) * kPost, kerb = edge(r, s, side);
            if (!free(s, side)) continue;
            if (town && (post + (side > 0)) % 3 == 0) add(ThingKind::STREET_LAMP, number, s, kerb + sign * 0.8f, -sign * 0.5f * kPi, 0.4f, 0.4f, 8, 0);
            else if (h % (town ? 4 : 3)) {
                const float crown = 3.2f + 2.4f * part(h, 16) - (town ? 0.8f : 0);
                const float beside = kerb + sign * (town ? 1.4f : 4.5f + 9 * part(h, 24));
                if (side > 0 && std::any_of(r.ramps.begin(), r.ramps.end(), [&](const adas::OnRamp& k) { return onRamp(k, s, beside, 3); })) continue;
                add(ThingKind::TREE, number, s, beside, 0, crown, crown, 5.5f + (town ? 2 : 6) * part(h, 0), 0);
            }
        }
    }
    for (size_t i = 0; i < r.signs.size(); ++i) add(ThingKind::SIGN, static_cast<uint32_t>(r.signs[i].s), r.signs[i].s, edge(r, r.signs[i].s, 1) + 0.9f, kPi, 0.65f, 0.1f, 2.85f, 2.2f);
    for (const Junction& j : r.junctions) {
        const uint32_t number = static_cast<uint32_t>(std::max(j.line, 0.0f)) * 4;
        const float lights[3][2] = {{1.0f, adas::kRoadHalfWidth + 0.9f}, {1.0f, -adas::kRoadHalfWidth - 0.9f}, {kCrossTo + 1.5f, adas::kRoadHalfWidth + 0.9f}};
        for (uint32_t k = 0; k < 3; ++k) {
            if (Thing* o = add(ThingKind::TRAFFIC_LIGHT, number + k, j.line + lights[k][0], lights[k][1], kPi, 0.32f, 0.25f, 3.35f, 2.4f)) { o->colour = colourOf(j.state); o->ours = true; }
        }
        for (int side : {-1, 1}) {
            const float middle = j.line + 0.5f * (kCrossFrom + kCrossTo);
            if (middle < from || middle > to) continue;
            const Spot p = spot(r, middle, static_cast<float>(side) * adas::kRoadHalfWidth);
            RoadArm a;
            toCar(at, p.u, p.v, a.x, a.y);
            a.heading = static_cast<float>(std::remainder(p.turned - at.turned, 2 * static_cast<double>(kPi))) + static_cast<float>(side) * 0.5f * kPi;
            a.width = kCrossTo - kCrossFrom;
            a.confidence = 0.95f * sight;
            if (a.x > -kBehind && a.x < 65) out.arms.push_back(a);
        }
    }
}

void Town::edges(Surroundings& out, const Place& at) const {
    for (int side : {-1, 1}) {
        RoadEdge& e = side < 0 ? out.left : out.right;
        e.confidence = 0.9f;
        for (const Strip& r : strips_) {
            if (r.road.count < 2) continue;
            size_t hint = r.road.count / 2;
            float here = 0, beside = 0;
            const bool on = find(r, at.u, at.v, hint, here, beside);
            if (on) e.kind = r.land == Land::TOWN && !r.link ? EdgeKind::KERB : r.land == Land::MOTORWAY && side < 0 ? EdgeKind::BARRIER : EdgeKind::GREEN;
            const float first = std::max({here - 12, r.begin, r.road.samples[0].s}), last = std::min({here + 58, r.end, r.road.samples[r.road.count - 1].s});
            for (float s = 2 * std::ceil(first / 2); s < last; s += 2) {
                const Spot p = spot(r, s, edge(r, s, side));
                RoadEdge::Point q;
                toCar(at, p.u, p.v, q.x, q.y);
                if (q.x < -12 || q.x > 58 || (!e.points.empty() && q.x < e.points.back().x + 0.5f)) continue;
                q.sigma = 0.05f + 0.006f * std::max(q.x, 0.0f);
                const float next = s + 1;
                const bool open = mouth(r, next, 1) || (sideRoad(r, slotOf(next, kSlot), side) && std::fabs(next - (static_cast<float>(slotOf(next, kSlot)) + 0.5f) * kSlot) < kSideHalf + 1);
                e.points.push_back(q);
                e.open.push_back(open);
            }
        }
        if (!e.open.empty()) e.open.back() = 0;
    }
}

std::shared_ptr<const Surroundings> Town::look(double now, Time t, const Place& at) {
    now_ = now;
    if (strips_.empty()) return nullptr;
    auto s = std::make_shared<Surroundings>();
    s->t = t;
    s->axes = 1;
    s->u = at.u; s->v = at.v; s->turned = static_cast<float>(at.turned);
    ground(*s, at);
    for (const Strip& r : strips_) things(*s, r, at);
    edges(*s, at);
    return s;
}

void Town::addPeople(adas::ObjectList& list, float s, float time) const {
    if (strips_.empty() || strips_.back().link || strips_.back().land != Land::TOWN) return;
    const Strip& r = strips_.back();
    constexpr float kEvery = 16.0f, kPace = 1.3f;
    const float walked = kPace * time;
    for (int slot = slotOf(s - 10 - walked, kEvery); slot <= slotOf(s + 60 + walked, kEvery); ++slot) for (int side : {-1, 1}) {
        const uint32_t h = dice(r, slot, side, 5);
        if (h % 5 > 2 || list.count >= adas::kMaxObjects) continue;
        const float way = h & 256 ? 1.0f : -1.0f, at = (static_cast<float>(slot) + part(h, 16)) * kEvery + way * walked;
        if (at < s - 10 || at > s + 60) continue;
        adas::ObjectData& o = list.objects[list.count++];
        o = {};
        o.id = 0x40000000u | (r.number & 0xfff) << 16 | (static_cast<uint32_t>(slot * 2 + (side > 0)) & 0xffff);
        o.class_id = adas::ObjectClass::PEDESTRIAN;
        o.variant = h;
        o.s = at;
        o.d = edge(r, at, side) + static_cast<float>(side) * (1.9f + 1.6f * part(h, 24));
        o.length = 0.5f; o.width = 0.55f; o.height = 1.62f + 0.22f * part(h, 8);
        o.yaw = way > 0 ? 0 : kPi;
        o.speed = way * kPace;
    }
}

} // namespace miles::demo
