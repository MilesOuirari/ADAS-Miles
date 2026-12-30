#include "miles/tracker.hpp"
#include "heading.hpp"
#include "road_user.hpp"
#include "sight_line.hpp"
#include "yolox.hpp"
#include <algorithm>
#include <cmath>

namespace miles {
namespace {

constexpr float  kStartScore   = 0.40f;    ///< A new road user needs a clear detection
constexpr float  kClearScore   = 0.35f;    ///< Clear detections choose their track first
constexpr float  kWorstMatch   = 16.0f;
constexpr int    kConfirmHits  = 3;
constexpr double kForgetNew    = 0.25;     ///< Unseen time after which a track ends [s]
constexpr double kForgetKnown  = 0.35;     ///< The same for confirmed tracks, plus
constexpr double kForgetPerHit = 0.04;     ///< this for every time it was seen
constexpr double kForgetAtMost = 1.0;
constexpr float  kSamePlace    = 0.5f;     ///< Overlap from which an unseen track is a copy of a seen one
constexpr double kLongestGap   = 2.0;      ///< Pause between pictures after which all starts again [s]
constexpr float  kKnownRange   = 0.15f;    ///< Largest uncertainty of a reliable track, share of the distance
constexpr float  kRoughRange   = 0.3f;     ///< Enough to warn: time to contact does not depend on the distance
constexpr float  kKnownSpeed   = 3.5f;     ///< Of its speed [m/s],
constexpr float  kKnownShare   = 0.20f;    ///< or when it comes closer quickly, share of that speed: then the time left is known as well
constexpr float  kSureScore    = 0.25f;    ///< Of a reliable track, where pictures without it count as 0;
constexpr float  kSureFrom     = 50.0f;    ///< closer than this less will do, as there is less time [m]
constexpr float  kFastRoad     = 70 / 3.6f; ///< Above this speed [m/s] people and cyclists need fewer looks to be known,
constexpr float  kNoTime       = 1.5f;     ///< if we are there in less than this time [s]
constexpr float  kClearPerson  = 0.50f;    ///< and they have at least this score
constexpr float  kShapeError   = 0.5f;     ///< Rounded rears, towbars, place of the lens in the car [m]
constexpr float  kScaleError   = 0.06f;    ///< Height of the lens and usual sizes, wrong in the same way for all vehicles: share of the distance
constexpr float  kNearSlope    = 0.20f;    ///< Wheels seen this steeply are closer than about 6 m
constexpr float  kLowestCar    = 1.25f;    ///< Few cars are lower than that [m]
constexpr float  kFlatFar      = 20.0f;    ///< Further away the pitch tells nobody's height well enough [m]
constexpr int    kFlatLooks    = 2;
constexpr float  kFlatScore    = 0.5f;     ///< Paint seldom scores more. Cars do from their first moment, some with 0.52 only: a higher limit hides them for a second
constexpr float  kPitchSigma   = 0.0055f;  ///< Calibration and hills together, measured on real drives [rad]
constexpr float  kUnknownPitch = 0.06f;    ///< Before the calibration is done

struct Followed {
    RoadUser user;
    Heading  heading = {};
    const Sighting* sighting = nullptr;    ///< In this picture
    bool  confirmed = false;
    float path_score = 0;                  ///< 0..1, how surely it was in our path lately
    bool  in_path = false;
    float tall = 0;                        ///< Height above the road that its last boxes show [m]
    int   tall_looks = 0;                  ///< Boxes that show it
    bool  proven = false;                  ///< It once was as tall or as clear as vehicles are
};

bool canLead(ObjClass c) { return c != ObjClass::PERSON; }
bool isCar(ObjClass c) { return c == ObjClass::CAR || c == ObjClass::TRUCK || c == ObjClass::BUS; }

} // namespace

struct Tracker::Impl {
    VehicleShape own;
    std::vector<Followed> users;
    std::vector<Sighting> sightings;
    std::vector<char> taken;
    Conditions around;
    CameraPose pose;
    LaneState  lanes;
    float curvature = 0;                   ///< Of our path from yaw rate and speed, smoothed
    Time  now = 0;
    bool  running = false;
    uint32_t next_id = 1, lead = 0;

    /// Middle of our path relative to the lens, `x` metres ahead of the lens, and
    /// its uncertainty.
    float path(float x, float& sigma, float& half) const {
        half = 1.75f;
        if (lanes.valid) {
            const float seen = std::max(15.0f, std::min(lanes.left.x_end, lanes.right.x_end));
            const float at = std::min(x, seen), further = x - at;
            auto side = [&](const LaneLine& l) {
                const float slope = l.c1 + at * (2 * l.c2 + at * 3 * l.c3);
                return l.at(at) + further * (slope + 0.5f * lanes.curvature * further);
            };
            const float a = side(lanes.left), b = side(lanes.right);
            half = std::clamp((b - a) / 2, 1.3f, 2.2f);
            sigma = 0.15f + 0.03f * further;
            return (a + b) / 2;
        }
        sigma = 0.3f + 0.5f * 4e-4f * x * x;
        return -own.lens_offset + 0.5f * curvature * x * x;
    }

    void see(const Intrinsics& cam, const SightLines& lines, const std::vector<Detection>& detections);
    void hide();
    void associate(bool clear);
    void forget();
    void judgePath(Followed& f, float dt);
    void judgeHeight(Followed& f) const;
    bool flat(const Followed& f) const;
    void chooseLead();
};

/// Detections as sight lines, without what cannot be a road user.
void Tracker::Impl::see(const Intrinsics& cam, const SightLines& lines, const std::vector<Detection>& detections) {
    sightings.clear();
    const float w = static_cast<float>(cam.width), h = static_cast<float>(cam.height), rim = 0.006f * std::max(w, h);
    for (const Detection& d : detections) {
        const Box& b = d.box;
        if (!(b.width() > 1 && b.height() > 1 && d.score > 0) || d.cls >= ObjClass::COUNT) continue;
        Sighting s;
        s.detection = d;
        const float u = (b.x0 + b.x1) / 2, v = (b.y0 + b.y1) / 2;
        s.left = lines.at(b.x0, v).right;
        s.right = lines.at(b.x1, v).right;
        s.top = lines.at(u, b.y0).down;
        s.bottom = lines.at(u, b.y1).down;
        if (!std::isfinite(s.left + s.right + s.top + s.bottom + d.score)) continue;
        s.noise = ((d.from_crop ? 0.3f : 0.6f) + 0.008f * boxDoubt(d.score) * std::max(b.width(), b.height())) * lines.perPixel();
        if (d.truncated) {
            if (b.x0 <= rim) s.left_edge = Sighting::CUT;
            if (b.x1 >= w - 1 - rim) s.right_edge = Sighting::CUT;
            if (b.y0 <= rim) s.top_edge = Sighting::CUT;
            if (b.y1 >= h - 1 - rim) s.bottom_edge = Sighting::CUT;
            // Else cut by the edge of the analysed band, which lies inside the picture.
            if (s.whole()) s.top_edge = s.bottom_edge = Sighting::CUT;
        }
        // Everything taller than the lens reaches above the horizon. Mirror images on
        // the bonnet and the own dashboard do not.
        if (pose.valid && s.bottom_edge == Sighting::CLEAR) {
            const float least = d.cls == ObjClass::PERSON ? 0.8f : 1.0f;
            const auto lowest = [&](float tall) { return s.bottom * std::max(0.0f, 1 - tall / around.camera_height); };
            if (s.top > lowest(least) + 0.04f) continue;
            // Close to us almost all cars reach clearly higher. What does not is mostly wet
            // road or a reflection. It may go on being a car that came closer, but does not start one.
            s.low = isCar(d.cls) && s.whole() && s.bottom > kNearSlope && s.top > lowest(kLowestCar);
        }
        sightings.push_back(s);
    }
    hide();
}

/// Marks edges that are covered by something in front.
void Tracker::Impl::hide() {
    for (Sighting& s : sightings) for (const Sighting& o : sightings) {
        const Box &a = s.detection.box, &b = o.detection.box;
        if (&s == &o || b.y1 < a.y1 + 0.02f * a.height()) continue;          // stands behind or beside
        const float across = std::min(a.x1, b.x1) - std::max(a.x0, b.x0), down = std::min(a.y1, b.y1) - std::max(a.y0, b.y0);
        if (across <= 0 || down <= 0) continue;
        auto cover = [](Sighting::Edge& e) { if (e == Sighting::CLEAR) e = Sighting::COVERED; };
        if (across > 0.35f * a.width()) cover(s.bottom_edge);
        if (down > 0.3f * a.height()) {
            if (b.x0 < a.x0 + 0.02f * a.width()) cover(s.left_edge);
            if (b.x1 > a.x1 - 0.02f * a.width()) cover(s.right_edge);
        }
    }
}

/// Best pairs first. Weak detections may only continue a confirmed track.
void Tracker::Impl::associate(bool clear) {
    struct Pair { float cost; size_t user, sighting; };
    std::vector<Pair> pairs;
    for (size_t i = 0; i < users.size(); ++i) {
        if (users[i].user.lastSeen() == now || (!clear && !users[i].confirmed)) continue;
        for (size_t j = 0; j < sightings.size(); ++j) {
            if (taken[j] || (sightings[j].detection.score >= kClearScore) != clear) continue;
            const float c = users[i].user.mismatch(sightings[j]) + (users[i].confirmed ? 0.0f : 2.0f);
            if (c < kWorstMatch) pairs.push_back({c, i, j});
        }
    }
    std::sort(pairs.begin(), pairs.end(), [](const Pair& a, const Pair& b) { return a.cost < b.cost; });
    for (const Pair& p : pairs) {
        if (taken[p.sighting] || users[p.user].user.lastSeen() == now) continue;
        users[p.user].user.measure(sightings[p.sighting], around);
        users[p.user].sighting = &sightings[p.sighting];
        taken[p.sighting] = 1;
    }
}

/// Ends tracks that were not seen for too long, or whose place in the picture
/// now belongs to another confirmed one: a single odd box must not end a known car.
void Tracker::Impl::forget() {
    auto place = [](const RoadUser& u) {
        const Sighting s = u.expected();
        return Box{s.left, s.top, s.right, s.bottom};
    };
    auto over = [&](const Followed& f) {
        const RoadUser& u = f.user;
        const double unseen = now - u.lastSeen();
        if (u.x() < 1.0f || u.x() > 400.0f || now - u.lastSized() > kForgetAtMost) return true;
        if (unseen <= 0) return false;
        const double known = std::min(kForgetAtMost, kForgetKnown + kForgetPerHit * u.hits());
        const double patience = f.confirmed && !u.atBorder() ? known : kForgetNew;
        if (unseen > patience) return true;
        for (const Followed& o : users)
            if (o.confirmed && o.user.lastSeen() == now && yolox::overlap(place(o.user), place(u)) > kSamePlace) return true;
        return false;
    };
    // Judge all before removing any: the others are looked at too.
    std::vector<uint32_t> gone;
    for (const Followed& f : users) if (over(f)) gone.push_back(f.user.id());
    users.erase(std::remove_if(users.begin(), users.end(), [&gone](const Followed& f) {
        return std::find(gone.begin(), gone.end(), f.user.id()) != gone.end();
    }), users.end());
}

void Tracker::Impl::judgePath(Followed& f, float dt) {
    if (f.user.lastSeen() != now) return;
    float sigma = 0, half = 0;
    const RoadUser& u = f.user;
    const float off = std::fabs(u.y() - path(u.x(), sigma, half));
    sigma = std::sqrt(sigma * sigma + u.sigmaY() * u.sigmaY() + 0.04f);
    const float limit = std::min(half, 0.5f * (own.width + u.width()));
    const float now_in = 1.0f / (1.0f + std::exp(-1.7f * (limit - off) / sigma));
    f.path_score += (now_in - f.path_score) * std::min(1.0f, dt / 0.35f);
    f.in_path = f.path_score > (f.in_path ? 0.35f : 0.6f);
}

/// The upper edge of what is painted on the road, or shines on it, lies on the road too, so it hardly looks taller than the
/// lens hangs, however long it is. The detector is never sure of such a thing either.
void Tracker::Impl::judgeHeight(Followed& f) const {
    if (!pose.valid || !isCar(f.user.cls())) return;
    if (f.sighting && f.sighting->whole()) {
        const float tall = around.camera_height * (1 - f.sighting->top / std::max(1e-3f, f.sighting->bottom));
        f.tall += (tall - f.tall) / static_cast<float>(std::min(++f.tall_looks, 8));
    }
    f.proven = f.proven || (f.user.hits() >= kConfirmHits && (f.user.score() >= kFlatScore || (f.tall_looks >= kFlatLooks && f.tall >= kLowestCar)));
}

/// Nothing stands there: it is followed, but nobody is told of it.
bool Tracker::Impl::flat(const Followed& f) const {
    return isCar(f.user.cls()) && !f.proven && f.tall_looks >= kFlatLooks && f.user.x() < kFlatFar;
}

void Tracker::Impl::chooseLead() {
    const Followed* best = nullptr;
    for (const Followed& f : users) {
        if (!f.confirmed || !f.in_path || !canLead(f.user.cls()) || flat(f)) continue;
        const RoadUser& u = f.user;
        const float speed = around.speed + u.vx();
        if (around.speed_known && speed < -1.5f - u.sigmaVx()) continue;      // oncoming
        if (u.turned() && std::fabs(u.vy(0)) > 1.5f) continue;  // crossing
        if (!best || u.x() < best->user.x()) best = &f;
    }
    lead = best ? best->user.id() : 0;
}

Tracker::Tracker(const VehicleShape& own) : impl_(std::make_unique<Impl>()) { impl_->own = own; }
Tracker::~Tracker() = default;
void Tracker::setOwnCar(const VehicleShape& own) { impl_->own = own; }

void Tracker::reset() {
    impl_->users.clear();
    impl_->running = false;
    impl_->lead = 0;
    impl_->curvature = 0;
}

void Tracker::update(Time t, const Intrinsics& cam, const CameraPose& pose, const EgoMotion& ego,
                     const LaneState& lanes, const std::vector<Detection>& detections) {
    Impl& m = *impl_;
    if (!std::isfinite(t) || cam.width < 1 || cam.height < 1 || cam.fx <= 0 || cam.fy <= 0) return;
    if (m.running && (t < m.now || t > m.now + kLongestGap)) reset();
    const float dt = m.running ? static_cast<float>(t - m.now) : 0.1f;
    if (dt <= 0) return;
    m.now = t;
    m.running = true;
    m.pose = pose;
    m.lanes = lanes;
    Conditions& a = m.around;
    a.camera_height = std::max(0.5f, pose.height);
    a.pitch_sigma = pose.valid ? kPitchSigma : kUnknownPitch;
    a.speed_known = std::isfinite(ego.speed_sigma) && std::isfinite(ego.speed);
    a.speed = a.speed_known ? ego.speed : 0;
    a.accel = std::isfinite(ego.accel) ? ego.accel : 0;
    a.yaw_rate = std::isfinite(ego.yaw_rate) ? ego.yaw_rate : 0;
    if (a.speed > 3) m.curvature += (std::clamp(a.yaw_rate / a.speed, -0.1f, 0.1f) - m.curvature) * std::min(1.0f, dt / 0.4f);

    m.see(cam, SightLines(RoadView{cam, pose, std::isfinite(ego.pitch_offset) ? ego.pitch_offset : 0}), detections);
    m.taken.assign(m.sightings.size(), 0);
    for (Followed& f : m.users) { f.user.predict(t, a); f.sighting = nullptr; }
    m.associate(true);
    m.associate(false);
    for (Followed& f : m.users) if (f.user.lastSeen() != t) f.user.miss();

    for (size_t j = 0; j < m.sightings.size(); ++j) {
        const Sighting& s = m.sightings[j];
        if (m.taken[j] || s.low || s.detection.score < kStartScore || !(s.widthSeen() || s.heightSeen())) continue;
        m.users.push_back({RoadUser(m.next_id++, t, s, a)});
        m.users.back().sighting = &s;
    }
    for (Followed& f : m.users) {
        f.confirmed = f.confirmed || f.user.hits() >= kConfirmHits;
        f.heading.update(dt, a.yaw_rate * dt, f.user, a, f.sighting);
        m.judgePath(f, dt);
        m.judgeHeight(f);
    }
    m.forget();
    m.chooseLead();
}

std::vector<Track> Tracker::tracks(Time t) const {
    const Impl& m = *impl_;
    std::vector<Track> out;
    if (!std::isfinite(t)) return out;
    for (const Followed& f : m.users) {
        if (!f.confirmed || m.flat(f)) continue;
        RoadUser u = f.user;
        u.predict(t, m.around);
        Track o;
        o.id = u.id();
        o.cls = u.cls();
        o.score = u.score();
        o.x = std::max(0.0f, u.x() - m.own.lens_to_bumper);
        o.y = u.y() + m.own.lens_offset;
        o.vx = u.vx();
        o.vy = u.vy(m.around.yaw_rate);
        o.ax = u.ax();
        o.sigma_x = std::hypot(u.sigmaX(), kShapeError, kScaleError * u.x());
        o.sigma_vx = u.sigmaRate() * u.x();
        if (o.vx < -0.1f) o.ttc = o.x / -o.vx;
        o.width = u.width();
        o.height = u.height();
        o.length = u.length();
        o.heading = f.heading.angle();
        o.heading_sigma = f.heading.sigma();
        o.body = f.heading.body(u, m.around.camera_height, m.around.pitch_sigma);
        o.age = static_cast<float>(t - u.born());
        o.unseen = static_cast<float>(t - u.lastSeen());
        o.in_path = f.in_path;
        const bool soon = (o.cls == ObjClass::PERSON || o.cls == ObjClass::BICYCLE) && o.score >= kClearPerson && m.around.speed_known &&
                          m.around.speed > kFastRoad && u.x() < kNoTime * m.around.speed;
        const bool known = m.pose.valid && u.looks() >= (soon ? 4 : 6) && t - u.begun() > (soon ? 0.35 : 0.7) && o.unseen < 0.35f &&
                           u.score() > kSureScore * std::min(1.0f, u.x() / kSureFrom) &&
                           o.sigma_vx < std::max(kKnownSpeed, -kKnownShare * u.vx());
        o.reliable = known && u.cuesAgree() && u.sigmaX() < kKnownRange * u.x();
        o.ttc_reliable = known && u.possible() && u.sigmaX() < kRoughRange * u.x();
        o.box = u.box();
        out.push_back(o);
    }
    std::sort(out.begin(), out.end(), [](const Track& a, const Track& b) { return a.x < b.x; });
    return out;
}

uint32_t Tracker::leadId() const { return impl_->lead; }

} // namespace miles
