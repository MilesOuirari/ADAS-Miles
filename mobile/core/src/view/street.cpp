#include "street.hpp"

#include "scene.hpp"

namespace miles::view {
namespace {

constexpr size_t kMaxThings = 90;
constexpr float  kBehind = -25.0f, kFar = 120.0f, kBeside = 70.0f;    // nothing is drawn beyond [m]

void fade(float& v, float to, float dt, float time) { v += clamp(to - v, -dt / time, dt / time); }
void follow(float& v, float to, float dt, float tau, bool snap) { v = snap ? to : v + (to - v) * approach(dt, tau); }

/// The shortest turn with the same result.
float whole(float a) { return std::remainder(a, 2.0f * kPi); }
/// The same for a line that has no front: the opposite direction is the same one.
float half(float a) { return std::remainder(a, kPi); }

struct Limits { float width_lo, width_hi, depth_lo, depth_hi, height_lo, height_hi; };
/// Sizes that make sense. Values outside come from bad measurements.
const Limits& limitsOf(ThingKind k) {
    static const Limits limits[] = {
        {0.2f, 0.5f,  0.2f, 0.5f,  2.0f, 8.0f},      // traffic light
        {0.1f, 0.5f,  0.1f, 0.5f,  3.5f, 13.0f},     // street lamp
        {0.08f, 0.6f, 0.08f, 0.6f, 1.0f, 12.0f},     // pole
        {0.3f, 2.5f,  0.05f, 0.4f, 0.8f, 7.0f},      // sign
        {0.6f, 14.0f, 0.6f, 14.0f, 0.5f, 26.0f},     // tree
        {2.0f, 90.0f, 3.0f, 30.0f, 2.5f, 40.0f},     // building
        {0.5f, 90.0f, 0.15f, 1.0f, 0.4f, 5.0f},      // barrier
    };
    return limits[std::min(static_cast<size_t>(k), std::size(limits) - 1)];
}
float sensible(float v, float lo, float hi) { return std::isfinite(v) ? clamp(v, lo, hi) : lo; }

bool wall(ThingKind k) { return k == ThingKind::BUILDING || k == ThingKind::BARRIER; }

/// Lamps that are on: red, yellow, green.
void lampsOf(LightColour c, float (&lit)[3]) {
    lit[0] = c == LightColour::RED || c == LightColour::RED_YELLOW;
    lit[1] = c == LightColour::YELLOW || c == LightColour::RED_YELLOW;
    lit[2] = c == LightColour::GREEN;
}

/// Place on a line of points nearest to `p`: its number with fraction, and the distance to the right of the line.
bool nearest(const std::vector<EdgeLine::Point>& line, V2 p, float& at, float& side) {
    float best = 1e9f;
    for (size_t i = 0; i + 1 < line.size(); ++i) {
        const V2 a = line[i].at, d = line[i + 1].at - a, q = p - a;
        const float n = dot(d, d);
        if (n < 1e-6f) continue;
        const float t = clamp(dot(q, d) / n, 0.0f, 1.0f), far = length2(q - t * d);
        if (far >= best) continue;
        best = far;
        at = static_cast<float>(i) + t;
        side = (d.x * q.y - d.y * q.x) / std::sqrt(n);
    }
    return best < 2.0f;
}

} // namespace

void Street::clear() { *this = Street{}; }

void Street::update(const LiveState* state, const Scene& scene, float dt) {
    dt = std::isfinite(dt) ? clamp(dt, 0.0f, 0.1f) : 0.0f;
    if (scene.jumped) clear();
    const float yaw_rate = scene.yaw_rate;
    const GroundField::Motion since{scene.speed * scene.moved, yaw_rate * scene.moved};
    GroundField::Motion ahead;
    const Surroundings* s = state ? state->around.get() : nullptr;
    if (s) {
        const double age = state->t - s->t;
        if (age > -0.5 && age < static_cast<double>(kForgotten)) ahead = {scene.speed * static_cast<float>(age), yaw_rate * static_cast<float>(age)};
        else s = nullptr;                                      // also when a time is not a number
    }
    follow(hush, std::max(0.35f * scene.alert[0], std::max(scene.alert[1], scene.alert[2])), dt, 0.1f, scene.jumped);

    // Everything stands still on the road while we drive on.
    for (ShownThing& o : things_) { o.pos = passed(o.pos, since.way, since.turn); o.heading = whole(o.heading - since.turn); }
    for (ShownPaint& c : paint_) { c.place.at = passed(c.place.at, since.way, since.turn); c.place.heading -= since.turn; }
    for (ShownEdge& e : edges_) for (EdgeLine::Point& p : e.line.points) p.at = passed(p.at, since.way, since.turn);

    updateThings(s, ahead, dt, scene.jumped);
    updateEdges(s, ahead, dt, scene.jumped);
    updatePaint(s, ahead, dt, scene.jumped);

    const EdgeLine* const lines[2] = {&edges_[0].line, &edges_[1].line};
    // The arms belong to the time of the map, like the field.
    std::vector<RoadArm> arms;
    if (s) arms = s->arms;
    for (RoadArm& a : arms) {
        const V2 p = passed({a.x, a.y}, ahead.way, ahead.turn);
        a.x = p.x; a.y = p.y;
        a.heading -= ahead.turn;
    }
    ground_.update(s ? s->ground.get() : nullptr, since, ahead, lines, arms, dt, scene.jumped);
}

void Street::updateThings(const Surroundings* s, GroundField::Motion ahead, float dt, bool snap) {
    for (ShownThing& o : things_) o.seen = false;
    const size_t before = things_.size();

    if (s) for (const Thing& t : s->things) {
        if (!t.id || t.kind >= ThingKind::COUNT || !std::isfinite(t.x + t.y + t.heading) || !(t.confidence > 0.2f)) continue;
        const V2 at = passed({t.x, t.y}, ahead.way, ahead.turn);
        if (at.x < kBehind || at.x > kFar || std::fabs(at.y) > kBeside) continue;
        const float heading = whole(t.heading - ahead.turn);
        const Limits& l = limitsOf(t.kind);
        const float width = sensible(t.width, l.width_lo, l.width_hi), depth = sensible(t.depth, l.depth_lo, l.depth_hi);
        const float height = sensible(t.height, l.height_lo, l.height_hi);
        const float bottom = sensible(t.bottom, 0.0f, height - std::min(0.3f, 0.5f * height));

        const auto far = [&](const ShownThing& o) {
            if (!wall(t.kind)) return length2(at - o.pos);
            // A wall that grows at one end moves its middle: compare across the wall and by the ends.
            const V2 d = at - o.pos, u{std::cos(o.heading), std::sin(o.heading)};
            const float along = std::max(std::fabs(dot(d, u)) - 0.5f * std::fabs(width - o.width), 0.0f);
            return std::hypot(along, u.x * d.y - u.y * d.x);
        };
        const float limit = t.kind == ThingKind::BUILDING ? 5.0f : t.kind == ThingKind::TREE ? 3.5f : 2.5f;
        ShownThing* o = nullptr;
        for (size_t i = 0; i < before; ++i) if (things_[i].id == t.id && things_[i].kind == t.kind && !things_[i].seen) { o = &things_[i]; break; }
        const auto other_wall = [&](const ShownThing& c) { return wall(t.kind) && std::fabs(whole(heading - c.heading)) > 0.8f; };
        if (o && (far(*o) > limit || other_wall(*o))) { o->id = 0; o = nullptr; }
        // A new number at the place of one that has just vanished: the same thing, found again.
        if (!o) for (size_t i = 0; i < before; ++i) {
            ShownThing& c = things_[i];
            if (c.seen || c.kind != t.kind || c.alpha < 0.05f || far(c) > 0.6f * limit || other_wall(c)) continue;
            if (c.id && std::any_of(s->things.begin(), s->things.end(), [&c](const Thing& u) { return u.id == c.id; })) continue;
            o = &c;
            break;
        }
        const bool fresh = !o;
        if (fresh) {
            if (things_.size() >= kMaxThings || t.confidence < 0.3f) continue;    // needs a little more to appear than to stay
            things_.push_back({});
            o = &things_.back();
            o->kind = t.kind;
            o->alpha = snap ? 1.0f : 0.0f;
            o->variety = 0.7f * static_cast<float>(t.id % 9);
        }
        const bool set = snap || fresh;
        o->id = t.id;
        o->seen = true;
        const float k = set ? 1.0f : approach(dt, 0.30f);
        o->pos = o->pos + k * (at - o->pos);
        o->heading = whole(set ? heading : o->heading + k * whole(heading - o->heading));
        follow(o->width, width, dt, 0.5f, set);
        follow(o->depth, depth, dt, 0.5f, set);
        follow(o->height, height, dt, 0.5f, set);
        follow(o->bottom, bottom, dt, 0.5f, set);
        follow(o->sure, smoothstep(0.25f, 0.70f, t.confidence), dt, 0.4f, set);
        if (!snap) fade(o->alpha, 1.0f, dt, kThingFade);
        float lit[3] = {};
        if (t.kind == ThingKind::TRAFFIC_LIGHT) lampsOf(t.colour, lit);
        for (int i = 0; i < 3; ++i) follow(o->lit[i], lit[i], dt, 0.07f, set);
        follow(o->ours, t.kind == ThingKind::TRAFFIC_LIGHT && t.ours ? 1.0f : 0.0f, dt, 0.15f, set);
        o->arrow = t.arrow < 0 ? -1 : t.arrow > 0 ? 1 : 0;
    }

    for (ShownThing& o : things_) {
        if (o.seen) continue;
        o.id = 0;
        fade(o.alpha, 0.0f, dt, kThingFade);
        // The colour of a light that is not seen any more would be old: it goes at once.
        for (float& l : o.lit) follow(l, 0.0f, dt, 0.07f, false);
    }
    things_.erase(std::remove_if(things_.begin(), things_.end(), [](const ShownThing& o) { return !o.seen && o.alpha <= 0; }), things_.end());
}

void Street::updateEdges(const Surroundings* s, GroundField::Motion ahead, float dt, bool snap) {
    const float gone = std::exp(-dt / 0.30f);
    for (int side = 0; side < 2; ++side) {
        ShownEdge& e = edges_[side];
        const RoadEdge* in = s ? side == 0 ? &s->left : &s->right : nullptr;
        if (in && (in->points.size() < 2 || in->points.size() > 200 || !(in->confidence > 0.2f))) in = nullptr;
        if (!in) {
            for (EdgeLine::Point& p : e.line.points) fade(p.shown, 0.0f, dt, kThingFade);
            if (std::all_of(e.line.points.begin(), e.line.points.end(), [](const EdgeLine::Point& p) { return p.shown <= 0; })) e.line.points.clear();
            continue;
        }
        const std::vector<EdgeLine::Point> old = std::move(e.line.points);
        std::vector<EdgeLine::Point>& p = e.line.points;
        p.clear();
        e.kind = in->kind;
        const float whole = smoothstep(0.2f, 0.6f, in->confidence);
        std::vector<V2> raw;
        std::vector<float> trust, goal;
        for (size_t i = 0; i < in->points.size(); ++i) {
            const RoadEdge::Point& q = in->points[i];
            const V2 to = passed({q.x, q.y}, ahead.way, ahead.turn);
            if (!(to.x > kBehind && to.x < kFar && std::fabs(to.y) < kBeside)) continue;
            const auto open = [&](size_t k) { return k < in->open.size() && in->open[k]; };
            const bool mouth = open(i) || (i > 0 && open(i - 1));
            const bool known = q.sigma >= 0 && std::isfinite(q.sigma);
            raw.push_back(to);
            trust.push_back(known ? 1.0f / (0.01f + std::min(q.sigma * q.sigma, 100.0f)) : 1e-3f);
            goal.push_back(mouth || !known ? 0.0f : whole * (1.0f - smoothstep(0.45f, 1.2f, q.sigma)));
        }
        for (size_t i = 0; i < raw.size(); ++i) {
            // Far points waver from one to the next, roads do not: each one leans on its neighbours, on the sure ones most.
            V2 mean, way;
            float weight = 0;
            for (size_t k = i > 4 ? i - 4 : 0; k < std::min(i + 5, raw.size()); ++k) {
                const V2 d = raw[k] - raw[i];
                const float w = trust[k] * std::exp(-dot(d, d) / 18.0f);
                mean = mean + w * d;
                weight += w;
                way = way + (k < i ? -1.0f : 1.0f) * d;
            }
            const float n = std::max(length2(way), 1e-3f);
            const V2 beside{-way.y / n, way.x / n};
            EdgeLine::Point to;
            to.at = raw[i] + (dot(mean, beside) / std::max(weight, 1e-6f)) * beside;       // only sideways: the ends stay
            float at = 0, off = 0;
            if (snap) {
                to.shown = goal[i];
            } else {
                if (nearest(old, to.at, at, off)) {
                    // Drawn = measured + what is left of the difference to the last picture.
                    const size_t a = static_cast<size_t>(at), b = std::min(a + 1, old.size() - 1);
                    to.shown = mix(old[a].shown, old[b].shown, at - static_cast<float>(a));
                    to.at = to.at + (gone * clamp(-off, -2.0f, 2.0f)) * beside;
                }
                fade(to.shown, goal[i], dt, kThingFade);
            }
            p.push_back(to);
        }
    }
}

void Street::updatePaint(const Surroundings* s, GroundField::Motion ahead, float dt, bool snap) {
    for (ShownPaint& c : paint_) c.seen = false;
    const GroundMap* map = s ? s->ground.get() : nullptr;
    if (!map) {
        map_known_ = false;
    } else {
        if (!map_known_ || map_version_ != map->version) places_ = GroundField::painted(*map);
        map_known_ = true;
        map_version_ = map->version;
        const size_t before = paint_.size();
        const float cs = std::cos(map->heading), sn = std::sin(map->heading);
        for (const PaintedPlace& in : places_) {
            PaintedPlace to = in;
            to.at = passed({map->x + cs * in.at.x - sn * in.at.y, map->y + sn * in.at.x + cs * in.at.y}, ahead.way, ahead.turn);
            to.heading = in.heading + map->heading - ahead.turn;
            if (!std::isfinite(to.heading) || !(to.at.x > kBehind && to.at.x < kFar && std::fabs(to.at.y) < kBeside)) continue;
            ShownPaint* c = nullptr;
            for (size_t i = 0; i < before; ++i)
                if (!paint_[i].seen && paint_[i].place.crossing == to.crossing && length2(paint_[i].place.at - to.at) < (to.crossing ? 3.0f : 1.2f)
                    && std::fabs(half(paint_[i].place.heading - to.heading)) < 0.5f) { c = &paint_[i]; break; }
            const bool fresh = !c;
            if (fresh) {
                if (paint_.size() >= 40) continue;
                paint_.push_back({to, snap ? 1.0f : 0.0f, true});
                continue;
            }
            c->seen = true;
            const float k = snap ? 1.0f : approach(dt, 0.35f);
            c->place.at = c->place.at + k * (to.at - c->place.at);
            c->place.heading += k * half(to.heading - c->place.heading);
            c->place.half_length += k * (to.half_length - c->place.half_length);
            c->place.half_width += k * (to.half_width - c->place.half_width);
            c->place.sure += k * (to.sure - c->place.sure);
            if (!snap) fade(c->alpha, 1.0f, dt, kThingFade);
        }
    }
    for (ShownPaint& c : paint_) if (!c.seen) fade(c.alpha, 0.0f, dt, kThingFade);
    paint_.erase(std::remove_if(paint_.begin(), paint_.end(), [](const ShownPaint& c) { return !c.seen && c.alpha <= 0; }), paint_.end());
}

} // namespace miles::view
