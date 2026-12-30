#include "miles/warnings.hpp"
#include "braking.hpp"
#include <algorithm>
#include <array>
#include <cmath>

namespace miles {
namespace {

// Closing in: braking that would be needed after the driver's reaction.
constexpr float kReaction        = 1.0f;      ///< [s]
constexpr float kHardBraking     = 5.0f;      ///< CRITICAL: harder than most drivers ever brake [m/s²]
constexpr float kFirmBraking     = 3.0f;      ///< CAUTION, when the speed difference grows
constexpr float kFirmSteady      = 3.6f;      ///< CAUTION, when it stays the same
constexpr float kLeastClosing    = 1.5f;      ///< Slower approaches are parking and queueing [m/s]
constexpr float kLeastSpeed      = 3.5f;      ///< [m/s]
constexpr float kDoubt           = 1.3f;      ///< Even if the other one is this many sigmas faster than measured,
constexpr float kDoubtShare      = 0.5f;      ///< this share of the braking must be needed
constexpr float kPersonSpeed     = 110 / 3.6f;   ///< Faster only on motorways. Hardly anybody walks there, so a person counts
constexpr float kPersonClear     = 0.45f;        ///< only with this score. A fifth of the mistakes have more, but they do not last long enough
constexpr float kPersonQuick     = 70 / 3.6f;    ///< Below, a short look at a person is enough. Above, also at a cyclist, if we are there
constexpr float kNoTime          = 1.5f;         ///< in less than this time [s] and he is and stays nearer than
constexpr float kCentral         = 0.8f;         ///< this to the middle of our path [m]
constexpr float kHidden          = 0.3f;         ///< Missing in the pictures for longer than this: hidden [s]
constexpr float kTooOld          = 0.6f;         ///< This long after the exposure the engine calls nothing reliable [s]

// Too close: German rule of thumb is 1.8 s, fines begin below 0.9 s.
constexpr float kGapBegin = 0.9f, kGapEnd = 1.1f;                    ///< [s]
constexpr float kGapSpeedBegin = 40 / 3.6f, kGapSpeedEnd = 35 / 3.6f;
constexpr float kGapFor = 2.0f;

constexpr float kSpeedingAgain = 60.0f;
constexpr float kShowInfo      = 4.0f;        ///< Messages without a condition that ends by itself [s]

constexpr size_t kKinds = static_cast<size_t>(AlertKind::COUNT);

/// Order when two alerts have the same level.
int urgency(AlertKind k) {
    switch (k) {
        case AlertKind::PERSON_AHEAD: return 7;
        case AlertKind::CLOSING_IN:   return 6;
        case AlertKind::TOO_CLOSE:    return 5;
        case AlertKind::LANE_DRIFT:   return 4;
        case AlertKind::SPEEDING:     return 3;
        case AlertKind::LEAD_MOVED:   return 2;
        default:                      return 1;
    }
}

/// How long something has been true; short interruptions only set it back a little.
class Lasting {
public:
    float update(bool now, float dt) { return time_ = std::max(0.0f, time_ + (now ? dt : -2 * dt)); }
    float time() const { return time_; }
    void  clear() { time_ = 0; }
private:
    float time_ = 0;
};

/// One kind of alert from its first to its last moment.
struct Active {
    AlertLevel level = AlertLevel::NONE;
    AlertLevel top   = AlertLevel::NONE;      ///< Highest level of this alert, kept after its end
    uint32_t   track = 0;
    Time       since = 0, ended = -1e9;
    Time       full = -1e9;                   ///< Last moment at the level CRITICAL
    float      quiet = 0;                     ///< Without a reason since [s]
    bool       announced = false;             ///< Has its serial number
    bool on() const { return level != AlertLevel::NONE; }
};

/// What is remembered about a road user besides its latest state.
struct Known {
    uint32_t id = 0;
    Track    last;
    Time     seen = 0;
    float    farthest = 0;                    ///< Largest distance so far [m]
    float    in_path = 0;                     ///< Without interruption [s]
    float    off_rate = 0;                    ///< Sideways speed relative to our path, smoothed [m/s]
    float    usual = 0, steady = 0;           ///< Speed relative to us, smoothed [m/s], and for how long it has been like that [s]
    float    firm_time = 0, hard_time = 0;    ///< How long braking has been needed [s]
    int      firm_looks = 0, hard_looks = 0;  ///< In how many pictures
    bool     no_time = false;                 ///< A person or cyclist right in front of us, and we are fast
    float    needed = 0;                      ///< [m/s²]

    /// Nothing appears for the first time right at our bumper while we drive: that
    /// is our own bonnet or a reflection. If it were real, a warning would be too late.
    bool credible(float speed) const { return farthest > 1.5f + 0.15f * speed; }
};

/// Distance to one lane border and how fast it changes.
struct Border {
    bool  known = false;
    float at = 0, rate = 0;
    void update(const LaneLine& l, float dt) {
        if (l.confidence < 0.5f || (known && std::fabs(l.c0 - at) > 0.8f)) { known = false; }
        if (l.confidence < 0.5f) return;
        if (!known) { known = true; at = l.c0; rate = 0; return; }
        const float g = std::min(1.0f, dt / 0.2f), off = l.c0 - (at + rate * dt);
        at += rate * dt + g * off;
        rate += 0.3f * g * off / 0.2f;
    }
};

} // namespace

struct Warner::Impl {
    WarningSettings set;
    float    half_car = 0.92f;                ///< Own car, middle to side [m]
    bool     running = false;
    Time     now = 0;
    float    dt = 0;
    uint32_t serial = 0;
    Alert    shown;
    std::array<Active, kKinds> alerts;
    std::vector<Known> known;

    Lasting close_time, speeding_time, drift_time, blind_time, moved_time;
    int     limit = 0;
    Time    limit_since = 0;
    struct Told { int limit; Time t; };
    std::vector<Told> speeding_told;
    Border   left, right;
    uint32_t waiting_behind = 0;              ///< Car ahead while we stand
    float    waiting_gap = 0;
    float    waiting_time = 0;

    Active& of(AlertKind k) { return alerts[static_cast<size_t>(k)]; }
    void clear();
    void raise(AlertKind k, AlertLevel level, uint32_t track);
    void quiet(AlertKind k, float release);
    void end(AlertKind k);

    void follow(const LiveState& s);
    void judge(Known& k, const Track& o, const LiveState& s);
    void closingIn(const LiveState& s, bool person);
    void tooClose(const LiveState& s);
    void speeding(const LiveState& s);
    void laneDrift(const LiveState& s);
    void leadMoved(const LiveState& s);
    void limitedView(const LiveState& s);
    void choose(LiveState& s);
};

void Warner::Impl::clear() {
    alerts.fill(Active());
    known.clear();
    speeding_told.clear();
    limit = 0;
    for (Lasting* l : {&close_time, &speeding_time, &drift_time, &blind_time, &moved_time}) l->clear();
    left = right = Border();
    waiting_behind = 0;
}

void Warner::Impl::raise(AlertKind k, AlertLevel level, uint32_t track) {
    Active& a = of(k);
    if (!a.on()) {
        a.top = AlertLevel::NONE;
        a.since = now;
    }
    if (level > a.top) { a.top = level; a.announced = false; }
    if (level == AlertLevel::CRITICAL) {
        if (now - a.full > 1) a.announced = false;       // it had eased: the same danger once more has to be heard
        a.full = now;
    }
    a.level = level;
    a.track = track;
    a.quiet = 0;
}

void Warner::Impl::quiet(AlertKind k, float release) {
    Active& a = of(k);
    if (a.on() && (a.quiet += dt) >= release) end(k);
}

void Warner::Impl::end(AlertKind k) {
    of(k).level = AlertLevel::NONE;
    of(k).ended = now;
}

/// Keeps the memory of road users up to date.
void Warner::Impl::follow(const LiveState& s) {
    for (const Track& o : s.tracks) {
        auto k = std::find_if(known.begin(), known.end(), [&](const Known& m) { return m.id == o.id; });
        if (k == known.end()) {
            known.push_back(Known());
            k = known.end() - 1;
            k->id = o.id;
            k->last = o;
            k->last.unseen = kInf;                       // so this counts as a new look
        }
        judge(*k, o, s);
        k->last = o;
        k->seen = now;
    }
    known.erase(std::remove_if(known.begin(), known.end(), [&](const Known& k) { return now - k.seen > 1.0; }), known.end());
}

/// How dangerous is this road user, and for how long already?
void Warner::Impl::judge(Known& k, const Track& o, const LiveState& s) {
    const bool  look = o.unseen < k.last.unseen + 0.5f * dt;       // measured again since the last call
    const bool  person = o.cls == ObjClass::PERSON;
    const float hidden = o.unseen - s.perf.age;                    // a slow phone does not hide anybody
    const bool  own_known = speedSure(s.ego);
    const float closing = -o.vx;
    Approach a = approach(o, s.ego);
    const float speed = a.speed, accel = own_known && std::isfinite(s.ego.accel) ? s.ego.accel : 0;
    const float curvature = std::isfinite(s.lanes.curvature) ? s.lanes.curvature : 0;

    k.farthest = std::max(k.farthest, o.x);
    // Sideways movement relative to the path we follow, not to our bonnet.
    const float off = o.y - s.lanes.pathAt(o.x), rate = o.vy - curvature * o.x * o.vx;
    k.off_rate += (rate - k.off_rate) * (k.in_path > 0 ? std::min(1.0f, dt / 0.3f) : 1.0f);
    k.in_path = o.in_path ? k.in_path + dt : 0;

    // Size and place on the road contradict each other on hills, but also when a box jumps to
    // another vehicle. That one seems to come closer all of a sudden, a real one does so for a while.
    k.usual = std::isfinite(k.last.unseen) ? k.usual + (o.vx - k.usual) * std::min(1.0f, dt / 0.4f) : o.vx;
    k.steady = hidden < 0.35f && std::fabs(o.vx - k.usual) < std::max(3.0f, 0.3f * closing) ? k.steady + dt : 0;
    const bool sure = o.reliable || (o.ttc_reliable && k.steady >= 0.7f);

    const float other = a.other_speed, contact = closing > 0.1f ? o.x / closing : kInf;
    const float reach = half_car + 0.5f * o.width + 0.3f;
    const float later = off + k.off_rate * std::min(contact, person ? 1.0f : 1.8f);
    const bool  leaves = off * k.off_rate > 0 && std::fabs(later) > reach;
    // Oncoming traffic and parked cars often stand in front of us in a bend.
    const float sideways = std::fabs(curvature) * speed * speed;
    float settle = o.id == s.lead_id || (person && speed < kPersonQuick) ? 0.2f : 0.5f;
    if (own_known && other < 1.5f && sideways > 1.0f) settle = 0.8f;
    const bool central = std::max(std::fabs(off), std::fabs(later)) < kCentral;
    k.no_time = (person || o.cls == ObjClass::BICYCLE) && central && own_known && speed >= kPersonQuick && o.x < kNoTime * speed;
    if (k.no_time) settle = 0.2f;
    bool ahead = o.in_path && sure && !o.refuted && s.pose.valid && !leaves && k.in_path >= settle && k.credible(speed);
    if (own_known && other < 1.5f) ahead = ahead && std::fabs(off) < reach;
    if (own_known && other < -2.5f && !(person && central)) ahead = ahead && sideways < 0.7f && std::fabs(off) < 0.9f && k.in_path >= 0.8f;

    const bool moving = speed > kLeastSpeed && closing > kLeastClosing;
    const auto braking_needed = [&] {
        return ahead && moving ? brakingNeeded(a, kReaction * set.closing_sensitivity) * set.closing_sensitivity : 0;
    };
    k.needed = braking_needed();
    // The benefit of the doubt: if it is as fast as it may well be, there must still be a danger.
    a.other_speed += kDoubt * (std::isfinite(o.sigma_vx) ? std::max(0.0f, o.sigma_vx) : 0);
    const float at_least = braking_needed() / kDoubtShare;

    // A driver who brakes already has seen it. The full alert stays if that is not nearly enough.
    const float braking = std::max(0.0f, -accel);
    float hard = kHardBraking, firm = o.ax < -0.3f ? kFirmBraking : kFirmSteady;
    if (braking > 1.0f) {
        hard = std::max(hard + 1.0f, 1.4f * braking);
        firm = std::max(firm + 1.0f, 1.4f * braking);
    }
    if ((hidden > kHidden || o.unseen > kTooOld) && s.pose.valid) return;     // neither better nor worse
    auto count = [&](bool yes, float& time, int& looks) {
        if (yes) { time += dt; looks += look; }
        else { time = std::max(0.0f, time - 2 * dt); if (time <= 0) looks = 0; }
    };
    count(std::min(k.needed, at_least) >= firm, k.firm_time, k.firm_looks);
    count(std::min(k.needed, at_least) >= hard, k.hard_time, k.hard_looks);
}

void Warner::Impl::closingIn(const LiveState& s, bool person) {
    const AlertKind kind = person ? AlertKind::PERSON_AHEAD : AlertKind::CLOSING_IN;
    // Cyclists are vehicles, but the driver may as well expect them under "people".
    const auto wanted = [&](ObjClass c) {
        if (person) return set.person;
        return set.closing_in || (set.person && c == ObjClass::BICYCLE);
    };
    if (!wanted(person ? ObjClass::PERSON : ObjClass::BICYCLE)) { if (of(kind).on()) end(kind); return; }

    const bool motorway = speedSure(s.ego) && s.ego.speed >= kPersonSpeed;
    AlertLevel level = AlertLevel::NONE;
    const Known* worst = nullptr;
    float tension = 0;                        // of the road user the alert is about
    Active& a = of(kind);
    for (const Known& k : known) {
        if ((k.last.cls == ObjClass::PERSON) != person || k.seen != now || !wanted(k.last.cls)) continue;
        if (person && motorway && k.last.score < kPersonClear) continue;
        if (k.id == a.track) tension = k.needed;
        AlertLevel l = AlertLevel::NONE;
        if (k.firm_time >= 0.5f && k.firm_looks >= 3) l = AlertLevel::CAUTION;
        if (k.no_time ? k.hard_looks >= 1 : k.hard_time >= 0.15f && k.hard_looks >= 2) l = AlertLevel::CRITICAL;
        if (l > level || (l == level && worst && k.needed > worst->needed)) { level = l; worst = &k; }
    }
    if (worst && level != AlertLevel::NONE) {
        // Just over, and it begins again: no second alert, unless it is more serious, or hard braking is needed once more.
        const bool renewed = worst->needed >= kHardBraking && (worst->id != a.track || level == AlertLevel::CRITICAL);
        const bool again = !a.on() && now - a.ended < 5 && level <= a.top && !renewed;
        if (!again) return raise(kind, level, worst->id);
    }
    if (a.on() && tension > 0.6f * kFirmBraking) { a.quiet = 0; a.level = std::min(a.level, AlertLevel::CAUTION); }
    else quiet(kind, 0.8f);
}

void Warner::Impl::tooClose(const LiveState& s) {
    Active& a = of(AlertKind::TOO_CLOSE);
    const Track* lead = s.lead();
    const bool usable = set.too_close && s.pose.valid && speedSure(s.ego) && lead && lead->reliable && lead->cls != ObjClass::PERSON &&
                        s.ego.speed + lead->vx > 5;
    const float gap = usable ? lead->x / std::max(0.1f, s.ego.speed) : kInf;
    // Somebody who just moved in front of us, or drives away, solves it without our driver.
    bool settled = false;
    for (const Known& k : known) if (lead && k.id == lead->id) settled = k.in_path > 2 && k.credible(s.ego.speed);
    const bool close = usable && gap < kGapBegin && s.ego.speed > kGapSpeedBegin && settled && lead->vx < 0.7f;
    close_time.update(close, dt);
    if (a.on()) {
        if (usable && gap < kGapEnd && s.ego.speed > kGapSpeedEnd) { a.quiet = 0; a.track = lead->id; }
        else quiet(AlertKind::TOO_CLOSE, 1.0f);
    } else if (close_time.time() >= kGapFor && now - a.ended > 20) {
        raise(AlertKind::TOO_CLOSE, AlertLevel::CAUTION, lead ? lead->id : 0);
    }
}

void Warner::Impl::speeding(const LiveState& s) {
    Active& a = of(AlertKind::SPEEDING);
    // A plate "when wet" is only shown: we do not know whether the road is wet.
    const int kmh = s.limit.kmh > 0 && !s.limit.wet_only && s.limit.confidence >= 0.5f ? s.limit.kmh : 0;
    if (kmh != limit) { limit = kmh; limit_since = now; speeding_time.clear(); }
    const float over = kmh ? s.ego.speed - static_cast<float>(kmh) / 3.6f : 0;
    const bool  fast = set.speeding && kmh && s.ego.speed_sigma < 1 && over > set.speeding_margin;
    // Behind a new sign everybody needs a moment, and slowing down is the right answer.
    speeding_time.update(fast && now - limit_since > 4 && s.ego.accel > -0.4f, dt);
    if (a.on()) {
        if (!fast || now - a.since > static_cast<double>(kShowInfo)) end(AlertKind::SPEEDING);
        return;
    }
    // Beneath a more urgent alert nobody would hear it, but it would count as told.
    for (const Active& other : alerts) if (other.level > AlertLevel::INFO) return;
    if (speeding_time.time() < 2) return;
    auto told = std::find_if(speeding_told.begin(), speeding_told.end(), [&](const Told& t) { return t.limit == kmh; });
    if (told == speeding_told.end()) told = speeding_told.insert(told, {kmh, -1e9});
    if (now - told->t < static_cast<double>(kSpeedingAgain)) return;
    told->t = now;
    raise(AlertKind::SPEEDING, AlertLevel::INFO, 0);
}

void Warner::Impl::laneDrift(const LiveState& s) {
    Active& a = of(AlertKind::LANE_DRIFT);
    const LaneState& l = s.lanes;
    const bool usable = set.lane_drift && l.valid && s.pose.valid && speedSure(s.ego) && s.ego.speed > 60 / 3.6f &&
                        l.width > 2.4f && l.width < 4.5f && std::fabs(l.curvature) * s.ego.speed * s.ego.speed < 1.2f;
    left.update(usable ? l.left : LaneLine(), dt);
    right.update(usable ? l.right : LaneLine(), dt);
    // Drifting is slow. Whoever changes lanes on purpose steers across the line; the
    // direction of the car shows that before the line itself moves quickly.
    auto drifts = [&](const Border& b, const LaneLine& line, float side) {
        const float gap = side * b.at - half_car, speed = -side * b.rate, heading = -side * line.c1 * s.ego.speed;
        return b.known && speed > 0.1f && std::max(speed, heading) < 0.35f && gap > -0.4f && gap < std::max(0.05f, 0.5f * speed);
    };
    const bool now_drifting = drifts(left, l.left, -1) || drifts(right, l.right, 1);
    drift_time.update(now_drifting, dt);
    if (a.on()) {
        const bool inside = left.known && right.known && -left.at > half_car + 0.2f && right.at > half_car + 0.2f;
        if (inside || !usable || now - a.since > static_cast<double>(kShowInfo)) quiet(AlertKind::LANE_DRIFT, 0.5f);
    } else if (drift_time.time() >= 0.4f && now - a.ended > 10) {
        raise(AlertKind::LANE_DRIFT, AlertLevel::CAUTION, 0);
    }
}

void Warner::Impl::leadMoved(const LiveState& s) {
    Active& a = of(AlertKind::LEAD_MOVED);
    const bool standing = set.lead_moved && speedSure(s.ego) && s.ego.speed < 0.4f;
    if (!standing) {
        waiting_behind = 0;
        if (a.on()) end(AlertKind::LEAD_MOVED);
        return;
    }
    if (a.on()) { if (now - a.since > static_cast<double>(kShowInfo)) end(AlertKind::LEAD_MOVED); return; }

    const Track* o = nullptr;
    for (const Track& t : s.tracks) if (t.id == waiting_behind) o = &t;
    if (!o) {                                 // out of sight: start again with whoever is there now
        o = s.lead();
        if (!o || o->cls == ObjClass::PERSON || o->x > 15) return;
        // The same car under a new number, or another one in its place.
        if (waiting_behind == 0 || std::fabs(o->x - waiting_gap) > 1.5f) { waiting_time = 0; waiting_gap = o->x; moved_time.clear(); }
        waiting_behind = o->id;
    }
    if (std::fabs(o->x - waiting_gap) < 1.0f && std::fabs(o->vx) < 0.5f) {
        waiting_time += dt;
        waiting_gap += (o->x - waiting_gap) * std::min(1.0f, dt);
    }
    moved_time.update(waiting_time >= 3 && o->x - waiting_gap >= 4 && o->unseen < 0.5f && o->vx > -0.5f, dt);
    if (moved_time.time() >= 0.4f) {
        raise(AlertKind::LEAD_MOVED, AlertLevel::INFO, o->id);
        waiting_time = 0;                     // once per stop
    }
}

void Warner::Impl::limitedView(const LiveState& s) {
    Active& a = of(AlertKind::LIMITED_VIEW);
    const bool blind = s.view.sight == Sight::BLIND;
    blind_time.update(blind, dt);
    if (a.on()) { if (blind) a.quiet = 0; else quiet(AlertKind::LIMITED_VIEW, 1.0f); }
    else if (blind_time.time() >= 5 && now - a.ended > 30) raise(AlertKind::LIMITED_VIEW, AlertLevel::INFO, 0);
}

/// The most urgent alert. It gets its number when it is first shown, so a
/// number that was heard once never comes back.
void Warner::Impl::choose(LiveState& s) {
    Active* best = nullptr;
    AlertKind kind = AlertKind::NONE;
    for (size_t i = 1; i < kKinds; ++i) {
        const AlertKind k = static_cast<AlertKind>(i);
        Active& a = alerts[i];
        if (a.on() && (!best || a.level > best->level || (a.level == best->level && urgency(k) > urgency(kind)))) { best = &a; kind = k; }
    }
    if (best && !best->announced) { ++serial; best->announced = true; }
    shown = Alert();
    shown.serial = serial;
    if (best) { shown.kind = kind; shown.level = best->level; shown.since = best->since; shown.track = best->track; }
    s.alert = shown;
}

Warner::Warner() : impl_(std::make_unique<Impl>()) {}
Warner::~Warner() = default;

void Warner::configure(const WarningSettings& s, float own_width) {
    impl_->set = s;
    impl_->half_car = 0.5f * (std::isfinite(own_width) ? std::clamp(own_width, 1.0f, 3.0f) : 1.84f);
    impl_->set.closing_sensitivity = std::isfinite(s.closing_sensitivity) ? std::clamp(s.closing_sensitivity, 0.5f, 1.6f) : 1.0f;
    impl_->set.speeding_margin = std::isfinite(s.speeding_margin) ? std::clamp(s.speeding_margin, 0.0f, 15.0f) : 1.4f;
}

void Warner::reset() {
    impl_->clear();
    impl_->running = false;
    impl_->shown = Alert();
    impl_->shown.serial = impl_->serial;                 // numbers go on: the app compares them
}

void Warner::update(LiveState& state) {
    Impl& w = *impl_;
    if (!std::isfinite(state.t)) { state.alert = w.shown; return; }
    // After a pause, or when the clock was changed, nothing old counts any more.
    if (w.running && std::fabs(state.t - w.now) > 1.5) reset();
    if (w.running && state.t <= w.now) { state.alert = w.shown; return; }
    w.dt = w.running ? static_cast<float>(state.t - w.now) : 0;
    w.now = state.t;
    w.running = true;

    w.follow(state);
    w.closingIn(state, false);
    w.closingIn(state, true);
    w.tooClose(state);
    w.laneDrift(state);
    w.speeding(state);
    w.leadMoved(state);
    w.limitedView(state);
    w.choose(state);
}

} // namespace miles
