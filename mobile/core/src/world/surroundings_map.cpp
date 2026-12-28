#include "masses.hpp"
#include "miles/surroundings.hpp"
#include "posts.hpp"
#include <algorithm>
#include <cmath>
#include <deque>

namespace miles {
using namespace world;
namespace {

constexpr double kLongestGap  = 3.0;       ///< Without news for longer the own movement is not known well enough [s]
constexpr double kKeepTrack   = 14.0;      ///< Own way behind us that is kept [m]
constexpr float  kAheadLook   = 60.0f;     ///< Length of road that is searched for edges and side roads [m]
constexpr float  kLensToFront = 1.7f;      ///< Tracks are measured from the bumper, the map from the lens [m]
constexpr float  kStandstill  = 0.8f;      ///< [m/s]
constexpr float  kTracksTo    = 45.0f;     ///< [m]
constexpr float  kNewsTime    = 0.35f, kNewsWay = 6.0f;            ///< A look counts fully when this much time and way lies since the last one [s, m]
constexpr float  kEdgeJump    = 0.6f;      ///< Per metre along the road; more is another edge [m]
constexpr float  kNetError    = 0.2f, kNetErrorAhead = 0.015f;   ///< What the real network adds to the error of an edge [m], per metre of distance
constexpr size_t kShortestEdge = 5;        ///< [m]
constexpr double kSameMouth   = 6.0;       ///< [m]

bool known(const EgoMotion& e) { return std::isfinite(e.speed_sigma) && std::isfinite(e.speed) && std::isfinite(e.yaw_rate); }

} // namespace

struct SurroundingsMap::Impl {
    GroundField field;
    RoadWalk    walk;
    Posts       posts;
    Masses      masses;
    Place       car;
    std::deque<Place> track;               ///< Where we drove
    std::vector<Section> road;             ///< Cross-sections of ours, from behind us to far ahead
    std::vector<Mouth> arms;
    std::shared_ptr<const GroundMap> drawn;                       ///< Field as last given out
    Time  now = 0;
    float speed = 0, yaw_rate = 0;
    float news = 1;                        ///< How much the last look can tell what the one before did not, 0..1
    double looked = 0;                     ///< Way and time that have passed since a look, in shares of those above
    bool  running = false;
    uint32_t next_id = 1, axes = 0;
    std::shared_ptr<const Surroundings> state;

    void restart(Time t);
    float drive(Time t, const EgoMotion& ego);
    std::vector<Cover> covers(const std::vector<Track>& tracks, const EgoMotion& ego) const;
    void explore(const LaneState& lanes, const std::vector<Cover>& covers, const SightPlane& sight, const SceneLook& look);
    void joinArms(const std::vector<Mouth>& found);
    RoadEdge edge(bool right) const;
    std::shared_ptr<const GroundMap> ground();
};

void SurroundingsMap::Impl::restart(Time t) {
    field.reset();
    posts.reset();
    masses.reset();
    road.clear();
    arms.clear();
    track.clear();
    drawn.reset();
    looked = 1;
    car = Place();
    now = t;
    axes = newGroundVersion();            // any number that was not used before
    running = true;
}

/// Moves the car on the map. Returns the way.
float SurroundingsMap::Impl::drive(Time t, const EgoMotion& ego) {
    const double dt = t - now, way = 0.5 * dt * (speed + ego.speed), turn = 0.5 * dt * (yaw_rate + ego.yaw_rate);
    car.u += way * std::cos(car.h + turn / 2);
    car.v += way * std::sin(car.h + turn / 2);
    car.h += turn;
    now = t;
    if (track.empty() || std::hypot(track.back().u - car.u, track.back().v - car.v) >= 1) track.push_back(car);
    while (track.size() > 2 && std::hypot(track[0].u - car.u, track[0].v - car.v) > kKeepTrack) track.pop_front();
    return static_cast<float>(std::fabs(way));
}

std::vector<Cover> SurroundingsMap::Impl::covers(const std::vector<Track>& tracks, const EgoMotion& ego) const {
    std::vector<Cover> out;
    for (const Track& o : tracks) {
        if (o.cls == ObjClass::PERSON || o.x > kTracksTo || !std::isfinite(o.x + o.y)) continue;
        Cover c;
        const float half = o.length / 2;
        car.out(o.x + kLensToFront + half, o.y, c.u, c.v);
        c.reach = half + 0.5f;
        c.standing = std::hypot(ego.speed + o.vx, o.vy + ego.yaw_rate * (o.x + kLensToFront)) < kStandstill + 0.03f * o.x;
        out.push_back(c);
    }
    return out;
}

/// Finds our road in the field, what leaves it and what stands beside it.
void SurroundingsMap::Impl::explore(const LaneState& lanes, const std::vector<Cover>& covers, const SightPlane& sight, const SceneLook& look) {
    float bend = 0;
    Place start = car;
    if (lanes.valid) {
        bend = lanes.curvature;
        start.h += std::clamp(0.5f * (lanes.left.c1 + lanes.right.c1), -0.1f, 0.1f);
    } else if (speed > 3) bend = yaw_rate / speed;
    walk.go(field, std::vector<Place>(track.begin(), track.end()), start, kAheadLook, std::clamp(bend, -0.05f, 0.05f), covers, car, sight.height());
    road = walk.sections();
    std::vector<std::vector<Section>> ways;
    joinArms(findMouths(field, road, walk.ends(), covers, car, sight.height(), ways));
    std::vector<const std::vector<Section>*> roads{&road};
    for (const auto& w : ways) roads.push_back(&w);
    masses.find(field, roads, car, sight, look, news, next_id);
}

/// The field as cells to draw. Only its place changes while nothing new was seen.
std::shared_ptr<const GroundMap> SurroundingsMap::Impl::ground() {
    auto g = drawn && drawn->version == field.version() ? std::make_shared<GroundMap>(*drawn) : std::make_shared<GroundMap>();
    if (g->version != field.version()) field.draw(*g);
    field.place(car, *g);
    drawn = g;
    return g;
}

void SurroundingsMap::Impl::joinArms(const std::vector<Mouth>& found) {
    std::vector<char> met(arms.size());
    for (const Mouth& m : found) {
        size_t best = arms.size();
        double nearest = kSameMouth;
        for (size_t i = 0; i < arms.size(); ++i) {
            const double d = std::hypot(arms[i].u - m.u, arms[i].v - m.v);
            if (!met[i] && d < nearest && std::cos(arms[i].h - m.h) > 0.3f) { nearest = d; best = i; }
        }
        if (best == arms.size()) {
            arms.push_back(m);
            arms.back().confidence *= news;
            met.push_back(1);
            continue;
        }
        Mouth& a = arms[best];
        met[best] = 1;
        a.u += news * (m.u - a.u);
        a.v += news * (m.v - a.v);
        a.h += news * static_cast<float>(std::remainder(m.h - a.h, 2 * 3.14159265358979));
        a.width += news * (m.width - a.width);
        a.depth = m.depth;
        a.confidence += news * (m.confidence - a.confidence);
    }
    for (size_t i = 0; i < arms.size(); ++i) {
        if (met[i]) continue;
        double x, y;
        car.in(arms[i].u, arms[i].v, x, y);
        // Beside and behind us it can not be checked any more.
        if (x > 6) arms[i].confidence *= 1 - 0.7f * news;
        if (x < -18) arms[i].confidence = 0;
    }
    arms.erase(std::remove_if(arms.begin(), arms.end(), [](const Mouth& m) { return m.confidence < 0.05f; }), arms.end());
}

/// One edge as a smooth line of points.
RoadEdge SurroundingsMap::Impl::edge(bool right) const {
    RoadEdge out;
    std::array<float, 8> kinds{};
    float sure = 0;
    const auto side = [&](size_t i) -> const Side& { return right ? road[i].right : road[i].left; };
    const auto isEdge = [&](size_t i) { return side(i).state == Side::EDGE; };
    for (size_t first = 0; first < road.size();) {
        if (!isEdge(first)) { ++first; continue; }
        // As long as it goes on without a jump it is one line. Scraps of it are not shown.
        size_t last = first;
        for (size_t j = first + 1; j < road.size() && j <= last + 3; ++j)
            if (isEdge(j) && std::fabs(side(j).off - side(last).off) < kEdgeJump * static_cast<float>(j - last)) last = j;
        if (last - first < kShortestEdge) { first = last + 1; continue; }
        if (!out.points.empty()) out.open.back() = 1;
        for (size_t i = first; i <= last; i += 2) {
            // Straight line through the neighbours.
            double sw = 0, sx = 0, sy = 0, sxx = 0, sxy = 0, sigma = 0;
            for (size_t j = std::max(first + 3, i) - 3; j <= std::min(last, i + 3); ++j) {
                const Side& o = side(j);
                if (o.state != Side::EDGE) continue;
                const double d = static_cast<double>(j) - static_cast<double>(i), w = 1 / (0.01 + o.sigma * o.sigma);
                sw += w; sx += w * d; sy += w * o.off; sxx += w * d * d; sxy += w * d * o.off; sigma += w * o.sigma;
            }
            const double spread = sxx - sx * sx / sw, slope = spread > 1e-6 ? (sxy - sx * sy / sw) / spread : 0;
            const double off = sy / sw - slope * sx / sw;
            double u, v, x, y;
            road[i].at.out(0, right ? off : -off, u, v);
            car.in(u, v, x, y);
            out.points.push_back({static_cast<float>(x), static_cast<float>(y), std::hypot(static_cast<float>(sigma / sw), kNetError + kNetErrorAhead * std::max(0.0f, static_cast<float>(x)))});
            out.open.push_back(0);
            const Side& s = side(i);
            if (x > 20 || s.state != Side::EDGE) continue;
            sure += 1;
            if (x > 0) kinds[s.parked ? 7 : static_cast<size_t>(std::min<int>(static_cast<int>(s.beside), 6))] += 1;
        }
        first = last + 1;
    }
    if (out.points.empty()) return out;
    const size_t most = static_cast<size_t>(std::max_element(kinds.begin(), kinds.end()) - kinds.begin());
    if (kinds[most] > 0) switch (most) {
        case static_cast<size_t>(Surface::SIDEWALK): out.kind = EdgeKind::KERB; break;
        case static_cast<size_t>(Surface::GREEN):    out.kind = EdgeKind::GREEN; break;
        case static_cast<size_t>(Surface::PARKING):  out.kind = EdgeKind::PAINTED; break;
        case 7:                                      out.kind = EdgeKind::PARKED; break;
        default: break;
    }
    out.confidence = std::min(1.0f, sure / 8);
    return out;
}

SurroundingsMap::SurroundingsMap() : impl_(std::make_unique<Impl>()) {}
SurroundingsMap::~SurroundingsMap() = default;
void SurroundingsMap::reset() { *impl_ = Impl(); }
std::shared_ptr<const Surroundings> SurroundingsMap::current() const { return impl_->state; }

void SurroundingsMap::update(Time t, const Intrinsics& cam, const CameraPose& pose, const EgoMotion& ego,
                             const LaneState& lanes, const std::vector<Track>& tracks, const SceneLook& look) {
    Impl& m = *impl_;
    if (!std::isfinite(t)) return;
    const bool moves = known(ego);
    if (!m.running || t < m.now || t > m.now + kLongestGap || !moves) {
        m.restart(t);
        m.state.reset();
        if (!moves) { m.running = false; return; }
        m.speed = ego.speed;
        m.yaw_rate = ego.yaw_rate;
    }
    const double dt = t - m.now;
    const float  way = m.drive(t, ego);
    m.speed = ego.speed;
    m.yaw_rate = ego.yaw_rate;
    m.field.follow(m.car, way, static_cast<float>(dt));
    m.looked += dt / kNewsTime + way / kNewsWay;

    const size_t cells = static_cast<size_t>(std::max(0, look.columns)) * static_cast<size_t>(std::max(0, look.rows));
    const bool whole = cells > 0 && look.surface.size() == cells && look.score.size() == cells && look.area.width() > 1 && look.area.height() > 1;
    const bool sees = pose.valid && pose.height > 0.3f && cam.fx > 0 && cam.fy > 0 && (whole || !look.lights.empty());
    const float offset = std::isfinite(ego.pitch_offset) ? ego.pitch_offset : 0;
    if (sees) {
        const Box area = whole ? look.area : Box{0, 0, static_cast<float>(cam.width), static_cast<float>(cam.height)};
        const SightPlane sight(RoadView{cam, pose, offset}, area, whole ? look.columns : 1, whole ? look.rows : 1);
        if (whole) {
            m.news = static_cast<float>(1 - std::exp(-m.looked));
            m.looked = 0;
            m.field.enter(m.car, sight, look);
            enterFeet(m.field, m.car, sight, look);
            m.field.settle();
            m.explore(lanes, m.covers(tracks, ego), sight, look);
        }
        m.posts.look(t, m.car, sight, look, tracks, m.next_id);
    }
    m.posts.forget(m.car);
    m.posts.judge(t, m.road);

    auto s = std::make_shared<Surroundings>();
    s->t = t;
    s->axes = m.axes;
    s->u = m.car.u;
    s->v = m.car.v;
    s->turned = static_cast<float>(m.car.h);
    s->ground = m.ground();
    s->left = m.edge(false);
    s->right = m.edge(true);
    m.posts.publish(t, m.car, m.road, m.field, s->things);
    m.masses.publish(m.car, s->things);
    for (const Mouth& a : m.arms) {
        RoadArm o;
        double x, y;
        m.car.in(a.u, a.v, x, y);
        o.x = static_cast<float>(x);
        o.y = static_cast<float>(y);
        o.heading = static_cast<float>(std::remainder(a.h - m.car.h, 2 * 3.14159265358979));
        o.width = a.width;
        o.confidence = a.confidence;
        s->arms.push_back(o);
    }
    m.state = std::move(s);
}

void advance(Surroundings& s, float speed, float yaw_rate, float dt) {
    if (!std::isfinite(speed) || !std::isfinite(yaw_rate) || !std::isfinite(dt) || dt == 0) return;
    const float turn = yaw_rate * dt, way = speed * dt;
    Place car;
    car.u = way * std::cos(turn / 2);
    car.v = way * std::sin(turn / 2);
    car.h = turn;
    const auto move = [&car](float& x, float& y) {
        double a, b;
        car.in(x, y, a, b);
        x = static_cast<float>(a);
        y = static_cast<float>(b);
    };
    s.u += way * std::cos(static_cast<double>(s.turned + turn / 2));
    s.v += way * std::sin(static_cast<double>(s.turned + turn / 2));
    s.turned += turn;
    const auto bend = [turn](float& h) { h = std::remainder(h - turn, 2 * 3.14159265f); };
    if (s.ground) {
        auto g = std::make_shared<GroundMap>(*s.ground);
        move(g->x, g->y);
        bend(g->heading);
        s.ground = std::move(g);
    }
    for (Thing& o : s.things) { move(o.x, o.y); bend(o.heading); }
    for (RoadArm& a : s.arms) { move(a.x, a.y); bend(a.heading); }
    for (RoadEdge* e : {&s.left, &s.right}) for (RoadEdge::Point& p : e->points) move(p.x, p.y);
    s.t += dt;
}

} // namespace miles
