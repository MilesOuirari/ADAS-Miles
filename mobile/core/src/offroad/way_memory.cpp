#include "miles/way_back.hpp"
#include "offroad/way_axes.hpp"
#include "offroad/way_file.hpp"

namespace miles {

using namespace offroad;

namespace {

constexpr double kPoint = 2;                        ///< Between two points [m]
constexpr double kShort = 20;                       ///< [m]
constexpr double kRolls = 0.8, kRollsStill = 0.5;   ///< GPS alone: so fast ... [m/s]
constexpr double kRollsFor = 3;                     ///< ... for so long in a row; less is the noise of GPS above a running engine [s]
constexpr double kCreeps = 4, kCreepsClear = 3;     ///< Or so far from the last point, for who climbs over rocks at walking speed [m], [sigmas]
constexpr double kJump = 8;                         ///< A point farther away than this and than the car drove lies behind a gap [m]
constexpr double kLongGone = 5;                     ///< Without a place for longer: a gap [s]
constexpr int    kParted = 10;                      ///< So many fixes in a row that contradict SLAM: GPS is right
constexpr double kPartedMetres = 15;
constexpr double kElsewhere = 500;                  ///< After a break: farther from the old way than this a new one begins [m]
constexpr double kAtStart = 50, kWorthIt = 100;     ///< After a break: back at its start, and it was longer than this [m]
constexpr double kAtEnd = 50, kOnWay = 20;          ///< After a break the way goes on from its end, else from the place beside the car [m]
constexpr double kGoodEnough = 30;                  ///< ... which only a place as good as this can tell, along one axis [m]
constexpr double kStray = 25;                       ///< So far beside the way the car goes a way of its own, and that is recorded too [m]
constexpr double kStrayAway = 100;                  ///< So far away the known way back is the one just driven [m]
constexpr double kNowEvery = 100;                   ///< Notes for the next start [m]
constexpr double kAfterBreak = 50;                  ///< Where the car is after the app was closed, without GPS: somewhere near the last point [m]
constexpr int64_t kHeldSource = int64_t{1} << 40;   ///< Zero of the direction of the motion sensors, apart from the pieces of SLAM

} // namespace

struct WayMemory::Impl : WayAxes {
    std::string path;
    WayFile file;
    std::vector<Mark> marks;
    std::vector<double> along;                      ///< Of each point, along the way from the start [m]
    Here   here;
    Guide  guide;
    bool   back = false;
    bool   begun = false;                           ///< The way axes lie fixed: the start was left
    bool   hole = false;                            ///< The next point does not hang together with the last one
    bool   torn = false;                            ///< ... because nobody knew the place for a while
    Return gps_back;                                ///< Of GPS, until the next point is recorded
    int32_t last = -1;                              ///< Point that the next one follows
    double driven = 0, at_last = 0;                 ///< Meter reading, and that of the last point [m]
    double way_slam = NAN;
    uint32_t piece = 0;
    Time   t = -1e18, seen = -1e18;                 ///< Of the last step; of the last known place
    float  side = 0, nose = 0;
    int    parted = 0;
    uint32_t version = 0;
    double rolls_for = 0, rolled = 0;               ///< GPS alone: fast enough for so long [s], and so far since then [m]
    bool   rolls = false;
    bool   resumed = false, same_drive = false;     ///< The way comes from a file, and nobody has looked yet whether the car is there
    bool   anew = false;
    int32_t end = -1;                               ///< Where the way back began
    double begun_at = -1e9;                         ///< Meter reading when its guide was made
    bool   stray = false;                           ///< Beside the way, recording
    float  climbed = NAN;
    double noted_at = 0;                            ///< Meter reading of the last WayNow

    Here locate(const SlamPose& pose) const { return WayAxes::locate(pose, here, driven); }
    double recorded() const { return last < 0 ? 0 : along[static_cast<size_t>(last)]; }

    // ---- one step

    void step(const SlamPose& pose) {
        if (!std::isfinite(pose.t)) return;
        const bool slam = placed(pose);
        if (pose.t < t - 5) { t = pose.t; seen = pose.t; way_slam = NAN; }      // the clock was set back
        const double dt = std::clamp(pose.t - t, 0.0, 1.0);
        t = std::max(t, pose.t);
        if (std::isfinite(pose.heading_sigma)) walk.turn(pose.t, static_cast<double>(levelHeading(pose)), slam ? static_cast<int64_t>(pose.piece) : kHeldSource + pose.piece, pose.standing);
        learnLook(pose, dt);

        // Meter reading: what SLAM drove, else what GPS says.
        double moved = 0;
        if (slam && std::isfinite(way_slam) && pose.piece == piece && (sized(pose) || !walk.fresh(pose.t))) { moved = std::clamp(pose.way - way_slam, 0.0, 100.0); rolls_for = 0; }
        else moved = byGps(walk.at(pose.t), dt);
        if (slam && pose.piece != piece && !walk.fresh(pose.t)) {               // only dead reckoning ties it to what was before
            here.lost_at = driven;
            here.lost = std::hypot(here.lost, 10 + (std::isfinite(pose.place_sigma) ? std::min(static_cast<double>(pose.place_sigma), 1000.0) : 50.0));
        }
        way_slam = slam ? pose.way : NAN;
        if (slam) piece = pose.piece;
        driven += moved;

        if (!begun) {
            // The start stays with the car until it rolls. By GPS alone that is known some seconds later.
            if (!(rolls_for > 0 && on_map.known) && !start(pose)) return;
            here = locate(pose);
            if (driven < kPoint || !here.known) return;
            begun = true;
            driven = at_last = 0;
            if (on_map.known) file.add(on_map);
            const double far = std::hypot(here.x, here.y);
            here.x = here.y = here.down = 0;
            seen = pose.t;
            note(here);
            driven = far;
            return;
        }
        reopen(pose);
        tieMap(pose);
        const Here believed = back ? guide.held(here) : here;
        here = locate(pose);
        if (!here.known) return;
        if (!here.estimated && here.lost > here.gps) here.lost = here.gps;      // GPS has tied both ends together again
        if (pose.t - seen > kLongGone) hole = torn = true;
        seen = pose.t;
        retie(pose, here);
        const bool rough = resumed && !here.estimated && here.gps > kGoodEnough;
        if (resumed && !here.estimated && !rough && !resume()) return;
        const bool again = believed.known && believed.estimated && !believed.alone && !here.estimated && !torn;
        if (again) gps_back = {true, here.x - believed.x, here.y - believed.y, here.gps, back ? guide.markHere() : last};
        if (back && !guide.tooShort()) { guide.follow(here, again ? gps_back : Return()); aside(pose); }
        else if (!rough) {
            record(pose);
            // Asked for before there was a way: it begins as soon as there is one.
            if (back && recorded() >= kShort && driven - begun_at > kShort) lead(last);
        }
        if (driven - noted_at > kNowEvery) noteNow();
    }

    /// What the car drove by GPS alone. In one that stands with a running engine nothing is still, and the noise of GPS looks like a walk.
    double byGps(const GpsWalk::Place& w, double dt) {
        const double v = w.known ? std::fabs(w.speed) : 0;
        if (v < (rolls ? kRollsStill : kRolls)) { rolls = false; rolls_for = rolled = 0; return 0; }
        rolls_for += dt;
        rolled += v * dt;
        if (rolls) return v * dt;
        rolls = rolls_for > kRollsFor;
        return rolls ? rolled : 0;
    }

    void record(const SlamPose& pose) {
        if (pose.standing || (here.alone && !walk.fresh(pose.t) && here.gps > 15)) return;
        if (driven - at_last > 0.75 * kPoint) note(here);
        else if (here.alone && last >= 0 && marks[static_cast<size_t>(last)].alone && !hole) {      // both by GPS, so the distance is a true one
            const WayPoint& p = marks[static_cast<size_t>(last)].p;
            const double away = std::hypot(here.x - static_cast<double>(p.x), here.y - static_cast<double>(p.y));
            if (away > std::max(kCreeps, kCreepsClear * here.gps)) { driven = at_last + away; note(here); }
        }
    }

    /// The way back from this point on, for a car that is here.
    void lead(int32_t from) {
        const int32_t at = withoutTurning(marks, from, here);
        end = at >= 0 && along[static_cast<size_t>(at)] >= kShort ? at : from;
        if (recorded() >= kShort) begun_at = driven;
        stray = false;
        guide.begin(marks, end, gps_back);
        guide.follow(here);
        ++version;                                  // other points lead home now
        noteNow();
    }

    /// Who leaves the way while going back may need the way he takes now.
    void aside(const SlamPose& pose) {
        const bool beyond = stray && guide.markNear() == end;        // on from the place where the way back begins now: what is new follows it without a hole
        if (!beyond && (!guide.beside() || guide.away() < std::max(kStray, 3 * std::min(here.gps, 30.0)))) {
            if (stray) last = end;
            stray = false;
            return;
        }
        if (!stray) {
            stray = true;
            last = guide.markNear();
            hole = hole || last + 1 != static_cast<int32_t>(marks.size());
            at_last = driven - 2 * kPoint;
        }
        const int32_t before = last;
        record(pose);
        if (last != before && guide.away() > kStrayAway) { lead(last); stray = true; }
    }

    /// The first good place after a break: does the old way belong to this drive? False: no, a new one begins.
    bool resume() {
        resumed = false;
        const auto away = [&](size_t i) { return std::hypot(here.x - static_cast<double>(marks[i].p.x), here.y - static_cast<double>(marks[i].p.y)); };
        size_t nearest = 0;
        for (size_t i = 1; i < marks.size(); ++i) if (away(i) < away(nearest)) nearest = i;
        if (!same_drive && (away(nearest) > kElsewhere || (away(0) < kAtStart && along[static_cast<size_t>(last)] > kWorthIt))) {
            file.beginAgain();
            clear();
            anew = true;
            return false;
        }
        // The way goes on from where the car is, and that need not be the end: it may have been on the way back.
        if (!back && away(static_cast<size_t>(last)) > std::max(kAtEnd, 3 * here.gps) && away(nearest) < std::max(kOnWay, 2.5 * here.gps)) last = static_cast<int32_t>(nearest);
        return true;
    }

    void noteNow() {
        noted_at = driven;
        WayNow n;
        n.back = back;
        n.climbed = climbed;
        n.end = back ? end : last;
        n.at = back && guide.markHere() >= 0 ? guide.markHere() : last;
        file.add(n);
    }

    /// A way from a file, and no GPS yet: most likely the car stands where it ended.
    void reopen(const SlamPose& pose) {
        if (tie.known || !placed(pose) || walk.fresh(pose.t) || marks.empty()) return;
        const WayPoint &p = marks.back().p, &q = marks[marks.size() > 4 ? marks.size() - 4 : 0].p;
        const double ahead = marks.size() > 1 ? std::atan2(p.y - q.y, p.x - q.x) : 0;
        tie.way.turn = wrap(ahead - static_cast<double>(levelHeading(pose)));
        tie.sigma = kAfterBreak;
        tieTo(pose, p.x, p.y, p.down);
        tie.heading_sigma = 30 * kDegree;
        here.lost_at = driven + 0.01;
        here.lost = std::hypot(here.lost, kAfterBreak);
    }
    /// The way began without GPS: as soon as map and level axes are joined, the way gets its place on the map.
    void tieMap(const SlamPose& pose) {
        if (on_map.known) return;
        const Here h = locate(pose);
        const MapPlace m = join.place(pose);
        if (placed(pose) && m.known && h.known) { setMap(m.lat, m.lon, static_cast<double>(m.heading) + look, h, static_cast<double>(m.altitude)); file.add(on_map); return; }
        // Never any SLAM: the direction is that of GPS, the place the last one known.
        const GpsWalk::Place w = walk.at(pose.t);
        if (placed(pose) || !walk.fresh(pose.t) || !w.known || w.heading_sigma > 20 * kDegree || marks.empty()) return;
        Here last_known = here;
        if (!last_known.known) { last_known.x = marks.back().p.x; last_known.y = marks.back().p.y; last_known.down = marks.back().p.down; }
        double lat, lon;
        walk.map().from(w.north, w.east, lat, lon);
        setMap(lat, lon, w.heading, last_known, w.altitude);
        file.add(on_map);
        here.lost_at = driven + 0.01;
        here.lost = std::hypot(here.lost, kAfterBreak);
        hole = torn = true;
    }

    void note(const Here& h) {
        Mark m;
        const double away = last < 0 ? 0 : std::hypot(h.x - static_cast<double>(marks[static_cast<size_t>(last)].p.x), h.y - static_cast<double>(marks[static_cast<size_t>(last)].p.y));
        if (last >= 0 && away < kPoint && !hole) return;
        m.p.x = static_cast<float>(h.x);
        m.p.y = static_cast<float>(h.y);
        m.p.down = static_cast<float>(h.down);
        m.p.side = side;
        m.p.nose = nose;
        m.p.estimated = h.estimated;
        m.p.gap = last >= 0 && (hole || away > std::max(kJump, 2 * (driven - at_last)) || static_cast<size_t>(last) + 1 != marks.size());
        m.driven = static_cast<float>(driven);
        m.fix = h.gps < 1e8 ? static_cast<float>(h.gps) : kInf;
        m.alone = h.alone;
        m.torn = torn;
        m.before = last;
        m.p.sigma = marks.empty() ? 0 : static_cast<float>(apart(marks[0].driven, marks[0].fix, marks[0].alone || h.lost > 0, m.driven, m.fix, m.alone));
        if (!std::isfinite(m.p.sigma)) m.p.sigma = static_cast<float>(h.lost + 0.01 * driven);
        along.push_back(last < 0 ? 0 : along[static_cast<size_t>(last)] + away);
        last = static_cast<int32_t>(marks.size());
        marks.push_back(m);
        file.add(m);
        hole = torn = resumed = false;
        gps_back = {};
        at_last = driven;
        ++version;
    }

    void clear() {
        marks.clear();
        along.clear();
        on_map = {};
        tie = {};
        guide.end();
        back = begun = hole = torn = resumed = stray = false;
        gps_back = {};
        last = end = -1;
        driven = at_last = noted_at = 0;
        rolls = false;
        rolls_for = rolled = 0;
        begun_at = -1e9;
        climbed = NAN;
        here = {};
        ++version;
    }
    bool read() {
        WayNow now;
        const bool fine = file.open(path, marks, on_map, now);
        for (size_t i = 0; i < marks.size(); ++i) {
            const int32_t b = marks[i].before;
            along.push_back(b < 0 ? 0 : along[static_cast<size_t>(b)] + std::hypot(static_cast<double>(marks[i].p.x - marks[static_cast<size_t>(b)].p.x), static_cast<double>(marks[i].p.y - marks[static_cast<size_t>(b)].p.y)));
        }
        if (!marks.empty()) {
            begun = hole = torn = true;
            last = static_cast<int32_t>(marks.size()) - 1;
            driven = at_last = noted_at = static_cast<double>(marks.back().driven);
            resumed = true;
            climbed = now.climbed;
            if ((now.back || now.newest) && now.end >= 0) last = now.end;
            if (now.back) {
                back = true;
                end = last;
                guide.begin(marks, end);
            }
        } else on_map = {};
        return fine;
    }
};

WayMemory::WayMemory() : impl_(new Impl) {}
WayMemory::~WayMemory() = default;

bool WayMemory::open(const std::string& path, bool same_drive) {
    impl_->clear();
    impl_->path = path;
    impl_->same_drive = same_drive;
    return impl_->read();
}

void WayMemory::save() { impl_->file.save(); }

void WayMemory::close(bool keep) {
    Impl& m = *impl_;
    if (m.begun && keep && !m.path.empty()) {
        // Who has arrived is not on the way back any more.
        if (m.back && m.guide.guide(m.here).state == WayState::ARRIVED) m.back = false;
        m.noteNow();
    }
    m.file.close(keep);
    m.path.clear();
}

void WayMemory::newWay() {
    impl_->file.beginAgain();
    impl_->clear();
}

void WayMemory::add(const SlamPose& pose) { impl_->step(pose); }

void WayMemory::gps(const GpsFix& fix, const SlamPose& pose) {
    Impl& m = *impl_;
    const bool taken = m.walk.fix(fix);
    if (taken) m.accuracy = kOneAxis * accuracyOf(fix);
    if (placed(pose)) {
        m.join.add(fix, pose);
        // SLAM can go wrong without noticing it; GPS with a good accuracy cannot for long.
        const MapPlace p = m.join.place(pose);
        const GpsWalk::Place w = m.walk.at(pose.t);
        if (taken && p.known && w.known) {
            double n, e;
            m.walk.map().to(p.lat, p.lon, n, e);
            const double off = std::hypot(n - w.north, e - w.east), sure = 3 * std::hypot(static_cast<double>(p.sigma), static_cast<double>(accuracyOf(fix)));
            m.parted = off > std::max(kPartedMetres, sure) ? m.parted + 1 : 0;
            if (m.parted >= kParted) { m.join.reset(); m.parted = 0; }
        }
    }
    SlamPose now = pose;
    if (!std::isfinite(now.t) || now.t < fix.t) now.t = fix.t;
    m.step(now);
}

void WayMemory::setLean(float side, float nose) { impl_->side = side; impl_->nose = nose; }
void WayMemory::setRolling(int way) { impl_->walk.feels(way); }
int  WayMemory::rolling() const { return impl_->walk.rolls(); }
void WayMemory::setClimbed(float up) { impl_->climbed = up; }
float WayMemory::climbed() const { return impl_->climbed; }
bool WayMemory::beganAnew() { const bool was = impl_->anew; impl_->anew = false; return was; }

void WayMemory::turned() { impl_->turned(); }

void WayMemory::goBack(bool on) {
    Impl& m = *impl_;
    if (on == m.back) return;
    m.back = on;
    ++m.version;                                    // other points lead home now, or none
    m.begun_at = -1e9;
    if (on) {
        m.lead(m.last);
        return;
    }
    if (m.guide.tooShort()) { m.guide.end(); m.noteNow(); return; }         // it was recording all the time
    // What comes now hangs on the place where the car is, not on the end of what it has driven back.
    const int32_t at = m.guide.markHere();
    if (at >= 0) m.last = at;
    m.hole = m.hole || m.last + 1 != static_cast<int32_t>(m.marks.size());
    m.at_last = m.driven;
    m.stray = false;
    m.guide.end();
    m.noteNow();
}

bool WayMemory::goingBack() const { return impl_->back; }

double WayMemory::length() const { return impl_->recorded(); }

WayGuide WayMemory::guide(const SlamPose& pose) {
    Impl& m = *impl_;
    const Here now = m.begun && std::isfinite(pose.t) ? m.locate(pose) : Here();
    WayGuide g;
    if (m.back && m.guide.running()) {
        g = m.guide.guide(now);
        // A long ring, and the car is where it began: nothing is missing, there is nothing to go back.
        if (g.state == WayState::EMPTY && length() >= kShort && now.known && std::hypot(now.x, now.y) < kShort) g.state = WayState::ARRIVED;
        return g;
    }
    g.estimated = !std::isfinite(pose.t) || !m.walk.fresh(pose.t);
    g.left = static_cast<float>(length());
    g.state = length() < kShort ? WayState::EMPTY : WayState::FORWARD;
    if (now.known) g.sigma = now.gps < 1e8 ? static_cast<float>(now.gps) : 0.3f;
    return g;
}

MapPlace WayMemory::onMap(const SlamPose& pose) const {
    const Impl& m = *impl_;
    return m.onMap(pose, m.begun && std::isfinite(pose.t) ? m.locate(pose) : Here());
}

std::shared_ptr<const WayLine> WayMemory::line() const {
    const Impl& m = *impl_;
    auto l = std::make_shared<WayLine>();
    l->points.reserve(m.marks.size());
    for (const Mark& k : m.marks) l->points.push_back(k.p);
    l->version = m.version;
    if (m.back) l->home = m.guide.route().points();
    l->north_known = m.on_map.known;
    l->north = static_cast<float>(m.on_map.way.turn);
    if (m.begun) {
        const Here h = m.back ? m.guide.drawn(m.here) : m.here;
        l->car_x = static_cast<float>(h.x);
        l->car_y = static_cast<float>(h.y);
        l->car_heading = h.heading_sigma < kMostUnsure ? static_cast<float>(h.heading) : std::numeric_limits<float>::quiet_NaN();
    }
    return l;
}

} // namespace miles
