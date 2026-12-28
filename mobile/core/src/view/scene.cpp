#include "scene.hpp"

namespace miles::view {
namespace {

constexpr size_t kMaxActors = 40;
constexpr float  kFar       = 160.0f;    ///< Nothing is drawn beyond this distance [m]

float angle(float a) { return std::remainder(a, 2.0f * kPi); }

/// Moves `v` towards `to` at a rate that covers 0..1 in `time` seconds.
void fade(float& v, float to, float dt, float time) {
    const float step = dt / time;
    v += clamp(to - v, -step, step);
}
void follow(float& v, float to, float dt, float tau, bool snap) { v = snap ? to : v + (to - v) * approach(dt, tau); }

struct Range { float lo, hi, usual; };
struct Shape { Range length, width, height; };

/// Sizes that make sense for a class. Values outside come from bad measurements.
const Shape& shapeOf(ObjClass c) {
    static const Shape shapes[] = {
        {{3.4f, 5.4f, 4.4f},   {1.5f, 2.1f, 1.84f},  {1.3f, 2.3f, 1.55f}},     // car
        {{5.5f, 14.0f, 10.0f}, {2.0f, 2.6f, 2.5f},   {2.4f, 4.0f, 3.6f}},      // truck
        {{8.0f, 18.0f, 11.5f}, {2.2f, 2.6f, 2.5f},   {2.6f, 4.0f, 3.1f}},      // bus
        {{1.8f, 2.5f, 2.2f},   {0.6f, 1.0f, 0.8f},   {1.3f, 1.9f, 1.65f}},     // motorcycle
        {{1.5f, 2.1f, 1.8f},   {0.45f, 0.8f, 0.6f},  {1.4f, 2.0f, 1.75f}},     // bicycle
        {{0.3f, 0.9f, 0.5f},   {0.4f, 0.9f, 0.55f},  {1.0f, 2.05f, 1.72f}},    // person
    };
    return shapes[std::min(static_cast<size_t>(c), std::size(shapes) - 1)];
}
float sensible(float v, const Range& r) { return std::isfinite(v) && v > 0.05f ? clamp(v, r.lo, r.hi) : r.usual; }

ModelId modelFor(ObjClass c, float height, ModelId now) {
    switch (c) {
        case ObjClass::TRUCK:      return ModelId::TRUCK;
        case ObjClass::BUS:        return ModelId::BUS;
        case ObjClass::MOTORCYCLE: return ModelId::MOTORCYCLE;
        case ObjClass::BICYCLE:    return ModelId::BICYCLE;
        case ObjClass::PERSON:     return ModelId::PERSON;
        case ObjClass::CAR:
        case ObjClass::COUNT:      break;
    }
    return height > (now == ModelId::VAN ? 1.78f : 1.88f) ? ModelId::VAN : ModelId::CAR;
}

bool aboutSomebodyAhead(const Alert& a) {
    return a.kind == AlertKind::CLOSING_IN || a.kind == AlertKind::TOO_CLOSE || a.kind == AlertKind::PERSON_AHEAD;
}

bool finite(const LaneLine& l) {
    for (const float v : {l.c0, l.c1, l.c2, l.c3, l.x_begin, l.x_end, l.confidence}) if (!std::isfinite(v)) return false;
    return std::fabs(l.c0) < 30.0f && std::fabs(l.c1) < 1.0f && std::fabs(l.c2) < 0.05f && std::fabs(l.c3) < 0.002f;
}
float cubic(const V4& c, float x) { return c.x + x * (c.y + x * (c.z + x * c.w)); }
V4    coefficients(const LaneLine& l) { return {l.c0, l.c1, l.c2, l.c3}; }
void  follow(V4& v, V4 to, float dt, float tau, bool snap) {
    follow(v.x, to.x, dt, tau, snap);
    follow(v.y, to.y, dt, tau, snap);
    follow(v.z, to.z, dt, tau, snap);
    follow(v.w, to.w, dt, tau, snap);
}

} // namespace

void Scene::clear() { *this = Scene{}; }

float Scene::pathAt(float x) const {
    const float turn = 0.5f * curvature * x * x;
    return mix(turn, cubic(lane_centre_, x), lanes_ * smoothstep(2.0f, 28.0f, x));
}

float Scene::roadHeading(float x) const {
    const float d = std::max(x, 0.0f);
    const float turn = curvature * d;
    const float lane = lane_centre_.y + d * (2.0f * lane_centre_.z + 3.0f * d * lane_centre_.w);
    return clamp(mix(turn, lane, lanes_), -0.8f, 0.8f);
}

void Scene::update(const LiveState* s, float dt) {
    dt = std::isfinite(dt) ? clamp(dt, 0.0f, 0.1f) : 0.0f;
    // A jump in time, such as a tap on the time line of a replay: show the new moment at once.
    jumped = s && known_ && !(std::fabs(s->t - last_ - static_cast<double>(dt)) < 0.8);
    if (jumped) { actors_.clear(); lines_.clear(); }
    // A replay may stand still or run eight times as fast: the world moves with the time of its states.
    moved = !s || !known_ ? dt : jumped ? 0.0f : std::max(0.0f, static_cast<float>(s->t - last_));
    updateOwn(s, dt, jumped || !known_);
    updateLines(s, dt, jumped);
    updateActors(s, dt, jumped);
    updatePath(s, dt, jumped || !known_);
    time += static_cast<double>(dt);
    known_ = s != nullptr;
    if (s) last_ = s->t;
}

void Scene::updateOwn(const LiveState* s, float dt, bool snap) {
    const auto number = [](float v, float limit) { return std::isfinite(v) ? clamp(v, -limit, limit) : 0.0f; };
    const EgoMotion e = s ? s->ego : EgoMotion{};
    const bool moving = s && std::isfinite(e.speed_sigma);       // infinite = speed unknown
    follow(speed, moving ? std::max(0.0f, number(e.speed, 90.0f)) : 0.0f, dt, 0.10f, snap);
    follow(accel, moving ? number(e.accel, 10.0f) : 0.0f, dt, 0.15f, snap);
    follow(lateral, moving ? number(e.lateral, 10.0f) : 0.0f, dt, 0.25f, snap);
    follow(curvature, s ? number(s->lanes.curvature, 0.08f) : 0.0f, dt, 0.22f, snap);
    yaw_rate = number(e.yaw_rate, 1.5f);
    follow(brake, accel < (brake > 0.5f ? -0.5f : -1.0f) ? 1.0f : 0.0f, dt, 0.06f, false);
    travelled += static_cast<double>(speed * moved);
    // The patterns on the road repeat after 4 and 15 m: wrapped, the number keeps its precision on long drives.
    if (travelled > 6000.0) travelled -= 6000.0;
}

void Scene::updateLines(const LiveState* s, float dt, bool snap) {
    for (ShownLine& l : lines_) l.seen = false;
    if (s) {
        const LaneState& lanes = s->lanes;
        const bool drifting = s->alert.kind == AlertKind::LANE_DRIFT && s->alert.level != AlertLevel::NONE;
        const struct { const LaneLine* line; bool own; } given[] = {
            {&lanes.left, true}, {&lanes.right, true}, {&lanes.left2, false}, {&lanes.right2, false}};
        const bool left_nearer = std::fabs(lanes.left.c0) < std::fabs(lanes.right.c0);
        for (const auto& g : given) {
            const LaneLine& in = *g.line;
            if (!finite(in) || in.confidence < 0.1f || in.x_end < in.x_begin + 2.0f) continue;
            // The same line as before is the one nearby, whatever it is called now: names change with the lane.
            const float at = clamp(in.x_begin, 5.0f, 25.0f);
            ShownLine* same = nullptr;
            float nearest = 0.9f;
            for (ShownLine& l : lines_) {
                const float d = std::fabs(l.line.at(at) - in.at(at));
                if (!l.seen && d < nearest) { nearest = d; same = &l; }
            }
            const bool fresh = !same;
            if (fresh) {
                lines_.push_back({});
                same = &lines_.back();
                same->line = in;
                same->dash = in.dashed ? 1.0f : 0.0f;
                same->own  = g.own ? 1.0f : 0.0f;
            }
            ShownLine& l = *same;
            l.seen = true;
            V4 c = coefficients(l.line);
            follow(c, coefficients(in), dt, 0.10f, snap || fresh);
            l.line.c0 = c.x; l.line.c1 = c.y; l.line.c2 = c.z; l.line.c3 = c.w;
            follow(l.line.x_begin, in.x_begin, dt, 0.3f, snap || fresh);
            follow(l.line.x_end, clamp(in.x_end, 4.0f, 120.0f), dt, 0.3f, snap || fresh);
            follow(l.dash, in.dashed ? 1.0f : 0.0f, dt, 0.25f, snap);
            follow(l.own, g.own ? 1.0f : 0.0f, dt, 0.25f, snap);
            const bool warn = drifting && g.own && (&in == &lanes.left) == left_nearer;
            follow(l.warn, warn ? 1.0f : 0.0f, dt, 0.12f, snap);
            const float to = mix(0.25f, 1.0f, smoothstep(0.15f, 0.7f, in.confidence));
            if (snap) l.alpha = to; else fade(l.alpha, to, dt, kFadeTime);
        }
    }
    for (ShownLine& l : lines_) if (!l.seen) fade(l.alpha, 0.0f, dt, kFadeTime);
    lines_.erase(std::remove_if(lines_.begin(), lines_.end(), [](const ShownLine& l) { return !l.seen && l.alpha <= 0; }), lines_.end());

    // Surface between the outermost lines and middle of the own lane.
    const ShownLine *left = nullptr, *right = nullptr;
    for (const ShownLine& l : lines_) {
        if (!l.seen) continue;
        if (!left  || l.line.at(5) < left->line.at(5))  left = &l;
        if (!right || l.line.at(5) > right->line.at(5)) right = &l;
    }
    const bool lane = s && s->lanes.valid && left && right && left != right;
    if (lane) {
        const bool hidden = road_alpha <= 0;
        follow(left_edge, coefficients(left->line), dt, 0.25f, snap || hidden);
        follow(right_edge, coefficients(right->line), dt, 0.25f, snap || hidden);
        follow(road_reach, std::max(left->line.x_end, right->line.x_end), dt, 0.4f, snap || hidden);
    }
    if (snap) road_alpha = lane; else fade(road_alpha, lane ? 1.0f : 0.0f, dt, 0.5f);

    const LaneState& in = s ? s->lanes : LaneState{};
    const bool l = finite(in.left) && in.left.confidence > 0.1f, r = finite(in.right) && in.right.confidence > 0.1f;
    const bool width = std::isfinite(in.width) && in.width > 1.5f && in.width < 7.0f;
    const bool centred = s && in.valid && ((l && r) || ((l || r) && width));
    if (centred) {
        V4 c = l ? coefficients(in.left) : coefficients(in.right);
        if (l && r) {
            const V4 o = coefficients(in.right);
            c = {0.5f * (c.x + o.x), 0.5f * (c.y + o.y), 0.5f * (c.z + o.z), 0.5f * (c.w + o.w)};
        } else {
            c.x += (l ? 0.5f : -0.5f) * in.width;
        }
        follow(lane_centre_, c, dt, 0.30f, snap || lanes_ <= 0);
    }
    if (snap) lanes_ = centred; else fade(lanes_, centred ? 1.0f : 0.0f, dt, 0.5f);
}

void Scene::updateActors(const LiveState* s, float dt, bool snap) {
    for (Actor& a : actors_) a.seen = false;
    const size_t before = actors_.size();

    if (s) for (const Track& t : s->tracks) {
        if (!t.id || !std::isfinite(t.x) || !std::isfinite(t.y) || t.x < -30.0f || t.x > kFar || std::fabs(t.y) > 60.0f) continue;
        if (t.cls >= ObjClass::COUNT || actors_.size() >= kMaxActors) continue;
        const V2 vel{std::isfinite(t.vx) ? clamp(t.vx, -90.0f, 90.0f) : 0.0f, std::isfinite(t.vy) ? clamp(t.vy, -30.0f, 30.0f) : 0.0f};
        const Shape& shape = shapeOf(t.cls);
        // The solid box, if there is one, belongs to the measured direction and says where the middle is.
        const Track::Body& b = t.body;
        const bool solid = b.length > 0 && std::isfinite(b.length + b.width + b.height) && std::fabs(b.ahead) < 15.0f && std::fabs(b.right) < 10.0f;
        const float length = sensible(solid ? b.length : t.length, shape.length), width = sensible(solid ? b.width : t.width, shape.width);
        const float height = sensible(solid ? b.height : t.height, shape.height);
        const float bumper = kLensToBumper + t.x;

        Actor* a = nullptr;
        for (size_t i = 0; i < before; ++i) if (actors_[i].id == t.id && !actors_[i].seen) a = &actors_[i];
        if (!a) {
            // A new number at the place of a road user that has just vanished: the same one, seen again.
            for (size_t i = 0; i < before; ++i) {
                Actor& o = actors_[i];
                const bool listed = std::any_of(s->tracks.begin(), s->tracks.end(), [&](const Track& u) { return u.id == o.id; });
                if (o.seen || (o.id && listed) || o.cls != t.cls || o.alpha < 0.15f) continue;
                if (std::fabs(o.pos.y - t.y) < 0.8f && std::fabs(o.pos.x - 0.5f * o.length - bumper) < 3.0f + 0.08f * bumper) { a = &o; break; }
            }
        }
        // Half extent along our axis: the measured point is the nearest one, the model is placed by its middle.
        const bool placed = solid && std::isfinite(t.heading) && t.heading_sigma < 0.5f;
        const auto middle = [&](float heading, float l, float w) {
            if (placed) return V2{bumper + b.ahead, t.y + b.right};
            const float sn = std::sin(heading), cs = std::cos(heading);
            return V2{bumper + 0.5f * (l * std::fabs(cs) + w * std::fabs(sn)), t.y + 0.5f * l * sn * std::fabs(cs)};
        };
        if (a) {
            const V2 to = middle(a->heading, a->length, a->width), off = to - (a->pos + moved * vel);
            if (std::fabs(off.x) > 5.0f + 0.12f * bumper || std::fabs(off.y) > 1.6f) { a->id = 0; a = nullptr; }
        }
        // A changed class must last: detectors waver between car and van.
        if (a && a->cls != t.cls && (a->other_class += dt) > 0.5f) { a->id = 0; a = nullptr; }
        // Front and rear are easily confused. If the opposite direction lasts, the vehicle is shown anew and does not spin.
        const bool faces = std::isfinite(t.heading) && t.heading_sigma < (a && a->measured_heading ? 0.8f : 0.5f);
        const bool reversed = a && faces && t.cls != ObjClass::PERSON && std::fabs(angle(t.heading - a->heading)) > 2.1f;
        if (a && !reversed) a->turned_round = 0;
        if (reversed && (a->turned_round += dt) > 0.4f) { a->id = 0; a = nullptr; }

        if (!a) {
            actors_.push_back({});
            a = &actors_.back();
            a->cls = t.cls;
            a->length = length; a->width = width; a->height = height;
            a->model = modelFor(t.cls, height, ModelId::CAR);
            a->heading = roadHeading(bumper);
            a->certainty = t.reliable ? 1.0f : 0.0f;
            a->ground = {speed + vel.x, 0};
            if (faces) a->heading = angle(t.heading);
            else if (a->ground.x < -4.0f) a->heading += kPi;     // clearly oncoming
            a->measured_heading = faces;
            a->pos = middle(a->heading, length, width);
            a->alpha = snap ? 1.0f : 0.0f;
        } else if (a->cls == t.cls) {
            a->other_class = 0;
            follow(a->length, length, dt, 0.6f, false);
            follow(a->width, width, dt, 0.6f, false);
            follow(a->height, height, dt, 0.6f, false);
            a->model = modelFor(a->cls, a->height, a->model);
        }
        a->id = t.id;
        a->seen = true;
        a->vel = vel;

        // Speed over the ground: our axes move and turn with us.
        const V2 over{vel.x + speed - yaw_rate * t.y, vel.y + yaw_rate * bumper};
        follow(a->ground.x, over.x, dt, 0.35f, false);
        follow(a->ground.y, over.y, dt, 0.35f, false);
        a->speed = length2(a->ground);
        const float road = roadHeading(bumper), before_turn = a->heading;
        const bool person = a->cls == ObjClass::PERSON;
        const float fastest = (person ? 4.0f : 2.5f) * dt;
        if (faces) {
            a->heading -= yaw_rate * moved;                      // our axes turn with us
            const float off = a->turned_round > 0 ? 0.0f : angle(t.heading - a->heading);
            a->heading = angle(a->heading + (snap ? off : clamp(off * approach(dt, 0.25f), -fastest, fastest)));
        } else if (a->speed > (person ? 0.6f : 2.5f)) {
            // Traffic keeps to the road direction; sideways speeds below 0.35 m/s are noise of the measurement.
            const float off = angle(std::atan2(a->ground.y, a->ground.x) - road);
            const float quiet = person ? 0.0f : clamp((t.reliable ? 0.35f : 1.2f) / a->speed, 0.015f, 0.25f);
            const auto calm = [quiet](float v) { return v > quiet ? v - quiet : v < -quiet ? v + quiet : 0.0f; };
            const float back = angle(off - kPi);
            const float to = std::fabs(off) < 0.6f ? road + 0.8f * calm(off) : std::fabs(back) < 0.6f ? road + kPi + 0.8f * calm(back) : road + off;
            a->heading = angle(a->heading + clamp(angle(to - a->heading) * approach(dt, 0.30f), -fastest, fastest));
        }
        a->measured_heading = faces;
        if (moved > 1e-4f) follow(a->turning, clamp(angle(a->heading - before_turn) / moved + yaw_rate, -1.5f, 1.5f), dt, 0.30f, false);
        // A car that faces against its movement is driving backwards.
        if (faces && !person && a->speed > 0.5f && a->ground.x * std::cos(a->heading) + a->ground.y * std::sin(a->heading) < -0.5f * a->speed) a->speed = -a->speed;
        a->travelled = std::fmod(a->travelled + a->speed * moved, 1000.0f);

        const V2 to = middle(a->heading, a->length, a->width);
        const V2 guess = a->pos + moved * a->vel;
        const float k = snap ? 1.0f : approach(dt, 0.18f);
        a->pos = guess + k * (to - guess);
        if (!snap) fade(a->alpha, 1.0f, dt, kFadeTime);

        const Alert& alert = s->alert;
        const bool named = alert.level != AlertLevel::NONE && alert.track == t.id && aboutSomebodyAhead(alert);
        // A warning needs no exact distance, but whoever it is about must be plain to see.
        follow(a->certainty, t.reliable || named ? 1.0f : 0.0f, dt, 0.25f, snap);
        follow(a->focus, named ? 1.0f : 0.0f, dt, 0.10f, snap);
        follow(a->lead, t.id == s->lead_id ? 1.0f : 0.0f, dt, 0.15f, snap);

        // Rear lamps light up when it loses speed or we get close quickly: both are measured.
        const float loses = (std::isfinite(t.ax) ? t.ax : 0.0f) + accel;
        const bool close_in = t.in_path && vel.x < -1.5f && t.x < -5.0f * vel.x;
        const bool facing_away = std::fabs(angle(a->heading - road)) < 1.0f;
        const float limit = a->brake > 0.5f ? -0.7f : -1.5f;
        const bool brakes = t.reliable && !person && facing_away && (close_in || (loses < limit && over.x > 0.5f));
        follow(a->brake, brakes ? 1.0f : 0.0f, dt, 0.08f, snap);
    }

    for (Actor& a : actors_) {
        if (a.seen) continue;
        a.id = 0;
        a.pos = a.pos + moved * a.vel;
        fade(a.alpha, 0.0f, dt, kFadeTime);
        follow(a.lead, 0.0f, dt, 0.15f, false);
        follow(a.focus, 0.0f, dt, 0.15f, false);
    }
    actors_.erase(std::remove_if(actors_.begin(), actors_.end(), [](const Actor& a) { return !a.seen && a.alpha <= 0; }), actors_.end());
}

void Scene::updatePath(const LiveState* s, float dt, bool snap) {
    int level = 0;
    if (s && aboutSomebodyAhead(s->alert)) level = static_cast<int>(s->alert.level);

    // It ends before the vehicle ahead, or before whoever the alert is about.
    const float reach = clamp(10.0f + 2.4f * speed, 12.0f, 75.0f);
    float to = reach;
    bool  ends = false;
    if (s) for (const Track& t : s->tracks) {
        if (!std::isfinite(t.x) || !t.id || !(t.id == s->lead_id || (level && t.id == s->alert.track))) continue;
        to = std::min(ends ? to : reach + 15.0f, std::max(t.x - 0.4f, 0.0f));
        ends = true;
    }
    follow(path_length, to, dt, ends ? 0.12f : 0.5f, snap);
    for (int i = 0; i < 3; ++i) follow(alert[i], level == i + 1 ? 1.0f : 0.0f, dt, level == i + 1 ? 0.08f : 0.25f, snap);

    const bool shown = s && (speed > 1.2f || level > 1);
    fade(path_alpha, shown ? smoothstep(0.5f, 3.0f, path_length) : 0.0f, dt, 0.4f);
    if (snap) path_alpha = shown ? 1.0f : 0.0f;
}

} // namespace miles::view
