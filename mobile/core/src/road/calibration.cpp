#include "calibration_claim.hpp"
#include "calibration_ground.hpp"
#include "calibration_solver.hpp"
#include "lanes_marks.hpp"
#include "miles/road.hpp"
#include <algorithm>
#include <cmath>

namespace miles {
namespace {

using calib::Belief;
using calib::Estimate;
using calib::PITCH;
using calib::YAW;
using calib::ROLL;
using calib::SIZE;

constexpr double kDegree = 3.14159265358979323846 / 180;
constexpr double kChunk = 1.0;               // s of usable driving summed up in one belief
constexpr size_t kKeep = 90;                 // beliefs, about two minutes of usable driving
constexpr size_t kFirst = 4;                 // beliefs without any old position: with fewer a single hilltop decides
constexpr size_t kSoon = 15;                 // beliefs until the camera must have confirmed what the sensors have measured
constexpr float  kStays = 0.7f;              // of the needed accuracy is enough to stay valid: distances must not flicker
constexpr int    kLoyal = 12;                // comparisons without success until an old position is doubted
constexpr double kUsualHeight = 1.25;        // m
constexpr double kUnsureHeight = 0.12;       // of the height, one standard deviation
constexpr double kLane = 3.5, kMotorwayLane = 3.63;          // m, middle of the usual ones. Motorways: 3.5 to 3.75
constexpr double kUnsureLanes = 0.10, kSameLanes = 0.05;     // of the width, one standard deviation
constexpr float  kFast = 30;                 // m/s. Slower ones may be on a country road with narrow lanes
constexpr size_t kLanes = 20;                // pictures
constexpr double kSameHeight = 0.05;         // of the height
constexpr double kHeightSeen = 0.045;        // of the height, one standard deviation: enough to judge an old one
constexpr float  kNearlyStanding = 3;        // m/s, there the camera learns nothing about its position
constexpr double kLongestHold = 20;          // s, then nobody knows what happened to the phone
constexpr double kStaleLines = 2.5;          // s until the lane finder has forgotten what it saw before a turn of the phone

/// Standard deviations that are good enough, the height as a share of it.
struct Need { double pitch, yaw, roll, size; };
constexpr Need kUseful{0.3 * kDegree, 0.4 * kDegree, 1.3 * kDegree, 0.06};     // The tracker counts on this pitch
constexpr Need kFresh{0.3 * kDegree, 0.4 * kDegree, 1.55 * kDegree, 0.06};     // On smooth roads only gravity tells roll
constexpr Need kExact{0.14 * kDegree, 0.16 * kDegree, 1.3 * kDegree, 0.05};

/// Two answers to the question where the phone points after the motion sensors felt a turn.
/// The next chunks of driving decide between them.
struct Doubt {
    static constexpr double kMost = 2.5;     // a single chunk never decides: hills and lane changes repeat their error
    static constexpr double kEnough = 4;     // logarithm of the likelihood ratio

    bool   open = false;
    bool   grave = false;                    ///< Distances would be wrong if the other one is true, and nobody knows
    double here[calib::UNKNOWNS] = {}, there[calib::UNKNOWNS] = {};   ///< In use; the other one
    double sigma[calib::UNKNOWNS] = {};      ///< Of the other one
    double score = 0;                        ///< Positive: the other one fits better
    double heard = 0;                        ///< What the score could be by now if all chunks agreed
    size_t chunks = 0;

    void add(const Belief& b) {
        double gain = 0, clear = 0;
        for (int i = 0; i < calib::UNKNOWNS; ++i) {
            const double step = there[i] - here[i];
            gain += step * b.value[i];
            for (int j = 0; j < calib::UNKNOWNS; ++j) {
                gain -= 0.5 * b.info[i][j] * (there[i] * there[j] - here[i] * here[j]);
                clear += 0.5 * b.info[i][j] * step * (there[j] - here[j]);
            }
        }
        score += std::clamp(gain, -kMost, kMost);
        heard += std::min(clear, kMost);
        ++chunks;
    }
    bool wrong() const { return open && score > kEnough; }
    bool settled() const { return score < -kEnough || heard > 4 * kEnough; }
};

/// True if patches of the road can hardly be found with `b` when `a` is right.
bool differs(const CameraPose& a, const CameraPose& b) {
    return std::fabs(a.pitch - b.pitch) > 0.15 * kDegree || std::fabs(a.yaw - b.yaw) > 0.3 * kDegree ||
           std::fabs(a.roll - b.roll) > 0.5 * kDegree || std::fabs(a.height / b.height - 1) > 0.02f;
}

double median(std::vector<float>& v) {
    const size_t k = v.size() / 2;
    std::nth_element(v.begin(), v.begin() + static_cast<long>(k), v.end());
    return static_cast<double>(v[k]);
}

} // namespace

struct Calibrator::Impl {
    // One chunk of driving
    std::vector<float> pitch, yaw;           ///< From vanishing points
    calib::GroundSum   ground;
    double             chunk_time = 0;       ///< Usable driving in this chunk [s]
    float              side_pull = 0;        ///< Largest lateral acceleration in it [m/s²]
    float              side_begin = 0, side_last = 0, side_way = 0;   ///< Position in the lane, to notice drifting
    bool               side_known = false;

    calib::GroundFlow flow;
    std::vector<calib::GroundShift> shifts;
    CameraPose        view;                  ///< Used for the patches. Only two pictures seen with the same one can be compared
    int               attempt = 0;           ///< Which pitch angle to try for them
    int               misses = 0;            ///< Comparisons since they were last found where the old position expects them
    std::vector<Belief> beliefs;             ///< Oldest first
    std::vector<float>  widths, fast_widths; ///< Lane widths divided by the camera height; the latter on motorways
    Belief     saved;                        ///< Known without these chunks: from the last drive or before a turn of the phone
    bool       have_saved = false;
    CameraPose home;                         ///< Where the phone sat before somebody took it out; valid once it is known
    calib::Claim claim;                      ///< It may sit there again

    uint32_t   turns = 0;                    ///< Last turn of the phone that was dealt with
    Time       turned = -1e18;               ///< When that was
    bool       held = false;                 ///< Somebody moves the phone right now
    bool       height_seen = true;           ///< The old position was confirmed by the road and not by lines alone
    bool       trusted = false;              ///< It turned, but the sensors have measured how far
    Doubt      doubt;

    Time       last = 0;
    bool       started = false;
    bool       gravity = false;
    bool       level = false;                ///< Nothing measures roll: most holders are straight
    float      gravity_pitch = 0, gravity_roll = 0;
    Estimate   now;
    CameraPose pose;

    Impl() { solve(); }
    Belief start() const;
    void   finishChunk();
    static double accuracy(const Estimate& e, const Need& need);
    void   checkHeight();
    void   solve();
    void   clearChunk();
    void   take(const MountTurn& turn);
    void   admitDoubt();
    void   believeClaim(const Belief& known, const Belief& seen);
    void   carryOn(const double (&mean)[calib::UNKNOWNS], const double (&sigma)[calib::UNKNOWNS], size_t chunks);
    bool   moved(int k, size_t count, double limit, double share) const;
    size_t chunksSinceMove() const;
};

/// What is known before the first metre.
Belief Calibrator::Impl::start() const {
    Belief b;
    b.add(PITCH, gravity ? gravity_pitch : 0.0, (gravity ? 2.5 : 6.0) * kDegree);
    b.add(YAW, 0, (trusted ? 20 : 5) * kDegree);           // Whoever turned the phone had a reason
    b.add(ROLL, gravity ? gravity_roll : 0.0, (gravity || level ? 1.5 : 2.5) * kDegree);
    b.add(SIZE, std::log(kUsualHeight), kUnsureHeight);
    // Lanes differ in width between countries and roads, so this counts little. Only those of motorways are alike.
    const bool motorway = fast_widths.size() >= kLanes;
    if (motorway || widths.size() > 100) {
        std::vector<float> w = motorway ? fast_widths : widths;
        b.add(SIZE, std::log((motorway ? kMotorwayLane : kLane) / median(w)), motorway ? kSameLanes : kUnsureLanes);
    }
    return b;
}

/// Share of the needed accuracy that is reached; 1 and more is enough.
double Calibrator::Impl::accuracy(const Estimate& e, const Need& need) {
    const auto part = [&](int k, double sigma) { return sigma * sigma / (e.sigma[k] * e.sigma[k]); };
    return std::min({part(PITCH, need.pitch), part(YAW, need.yaw), part(ROLL, need.roll), part(SIZE, need.size)});
}

/// Lines may have confirmed the old position alone, and they know hardly anything about the height. The road has to agree:
/// at the latest when it could have told the position without the old one. If it does not, only the height is forgotten:
/// the angles were confirmed.
void Calibrator::Impl::checkHeight() {
    if (!have_saved || height_seen) return;
    const Estimate alone = calib::combine(start(), beliefs);
    const double off = std::fabs(alone.mean[SIZE] - saved.value[SIZE] / saved.info[SIZE][SIZE]);
    const double unsure = std::hypot(alone.sigma[SIZE], 1 / std::sqrt(saved.info[SIZE][SIZE]));
    const bool   enough = alone.sigma[SIZE] < kHeightSeen;
    if (!enough && off < 2 * unsure) return;
    height_seen = true;
    if (off < kSameHeight || (enough && off < unsure)) return;
    for (int k = 0; k < calib::UNKNOWNS; ++k) saved.info[SIZE][k] = saved.info[k][SIZE] = 0;
    saved.value[SIZE] = 0;
}

void Calibrator::Impl::solve() {
    std::vector<Belief> all = beliefs;
    if (have_saved) all.push_back(saved);
    now = calib::combine(start(), all);
    pose.pitch  = static_cast<float>(now.mean[PITCH]);
    pose.yaw    = static_cast<float>(now.mean[YAW]);
    pose.roll   = static_cast<float>(now.mean[ROLL]);
    pose.height = static_cast<float>(std::exp(now.mean[SIZE]));

    // How much of the needed accuracy is reached, and has enough road been seen? A position that was confirmed or
    // measured is useful at once, but the camera has to make it exact soon.
    const bool   early = trusted && beliefs.size() < kSoon;
    const double needed = early ? 0 : trusted ? 3 : static_cast<double>(kFirst);
    const double seen = needed > 0 ? static_cast<double>(beliefs.size()) / needed : 1;
    pose.progress = static_cast<float>(std::min({1.0, seen, accuracy(now, !trusted ? kFresh : early ? kUseful : kExact)}));
    pose.valid = !held && pose.progress >= (pose.valid ? kStays : 0.999f);
    if (pose.valid) pose.progress = 1;
    if (held) pose.progress = 0;
}

/// True if the last `count` chunks agree about the unknown `k` but are off by more than `limit`.
/// `share` of them is enough.
bool Calibrator::Impl::moved(int k, size_t count, double limit, double share) const {
    if (beliefs.size() < count) return false;
    const std::vector<Belief> late(beliefs.end() - static_cast<long>(count), beliefs.end());
    std::vector<Belief> early(beliefs.begin(), beliefs.end() - static_cast<long>(count));
    if (early.size() < 3 && !have_saved) return false;
    if (have_saved) early.push_back(saved);
    const Estimate fresh = calib::combine(start(), late), before = calib::combine(start(), early);
    const double off = fresh.mean[k] - before.mean[k];
    if (std::fabs(off) < std::max(limit, 3.5 * std::hypot(fresh.sigma[k], before.sigma[k]))) return false;
    // Many chunks say nothing about roll and height: then the others count, if there are some.
    const bool seldom = k == ROLL || k == SIZE;
    const double vague = k == SIZE ? 0.12 : (k == ROLL ? 2.0 : 1.0) * kDegree;
    double known = 0, agree = 0;
    for (const Belief& b : late) {
        double value, sigma;
        if (!b.single(k, value, sigma) || sigma > vague) continue;
        ++known;
        if ((value - before.mean[k]) * off >= 0.4 * off * off) ++agree;
    }
    return known >= (seldom ? 3 : share * static_cast<double>(count)) && agree >= share * known;
}

/// Number of chunks since the phone was moved, 0 if it was not.
size_t Calibrator::Impl::chunksSinceMove() const {
    // Changing the lane turns the car against the lines for some seconds, and hilltops
    // tilt the road: small differences must last longer. Single bad chunks do not count then.
    struct Rule { int unknown; size_t chunks; double limit, share; };
    for (const Rule& r : {Rule{PITCH, 2, 2.0 * kDegree, 1}, Rule{PITCH, 3, 1.3 * kDegree, 1}, Rule{PITCH, 6, 1.0 * kDegree, 1},
                          Rule{YAW, 2, 6.0 * kDegree, 1}, Rule{YAW, 6, 1.3 * kDegree, 1},
                          Rule{PITCH, 10, 0.55 * kDegree, 0.8}, Rule{YAW, 10, 0.8 * kDegree, 0.8},
                          Rule{ROLL, 10, 2.0 * kDegree, 0.8}, Rule{ROLL, 20, 2.0 * kDegree, 0.8},
                          Rule{SIZE, 10, 0.08, 0.8}, Rule{SIZE, 20, 0.08, 0.8}})
        if (moved(r.unknown, r.chunks, r.limit, r.share)) return r.chunks;
    return 0;
}

void Calibrator::Impl::finishChunk() {
    Belief b, g;
    bool ground_usable = ground.belief(g);
    if (pitch.size() >= 3) {
        const double p = median(pitch), y = median(yaw);
        double drift = 0, drift_sigma = 0.5 * kDegree;
        if (side_known && side_way > 8) {
            drift = (side_last - side_begin) / side_way;
            drift_sigma = 0.15 * kDegree + 0.03 / side_way;
        }
        double value, sigma;
        // Patches are searched near the expected place only. With a wrong pitch they match at random.
        if (ground_usable && g.single(PITCH, value, sigma) && std::fabs(value - p) > 1.0 * kDegree + sigma) ground_usable = false;
        // During a lane change only the patches show the driving direction.
        const bool aslant = ground_usable && g.single(YAW, value, sigma) && std::fabs(value - y - drift) > 0.8 * kDegree + sigma;
        b.add(PITCH, p, 0.4 * kDegree);
        // In a bend the car does not move exactly where it points.
        if (!aslant) b.add(YAW, y + drift, std::hypot(0.3 * kDegree, drift_sigma + 0.15 * kDegree * static_cast<double>(side_pull)));
    }
    if (ground_usable) b.add(g);
    if (!b.empty()) {
        beliefs.push_back(b);
        if (beliefs.size() > kKeep) beliefs.erase(beliefs.begin());
        if (doubt.open) doubt.add(b);
        if (doubt.wrong()) {
            const Doubt d = doubt;
            carryOn(d.there, d.sigma, std::min(d.chunks, beliefs.size()));
        } else if (doubt.settled()) {
            doubt.open = false;
        }
        const size_t fresh = chunksSinceMove();
        if (fresh > 0) {
            beliefs.erase(beliefs.begin(), beliefs.end() - static_cast<long>(fresh));
            have_saved = trusted = doubt.open = false;
            widths.clear();
            fast_widths.clear();
            ground = calib::GroundSum();
            flow.reset();
        }
        checkHeight();
        solve();
        if (!have_saved) attempt = 0;
    }
    clearChunk();
}

void Calibrator::Impl::clearChunk() {
    pitch.clear(); yaw.clear();
    ground.next();
    chunk_time = 0;
    side_pull = 0;
    side_known = false;
    side_way = 0;
}

/// Goes on from a pose that was not seen but concluded. Only the last `chunks` belong to it.
void Calibrator::Impl::carryOn(const double (&mean)[calib::UNKNOWNS], const double (&sigma)[calib::UNKNOWNS], size_t chunks) {
    beliefs.erase(beliefs.begin(), beliefs.end() - static_cast<long>(chunks));
    saved = Belief();
    for (int k = 0; k < calib::UNKNOWNS; ++k) saved.add(k, mean[k], sigma[k]);
    height_seen |= !have_saved;                            // without an old position it came from the road
    have_saved = trusted = true;
    doubt.open = false;
    flow.reset();
}

/// The phone sits where it was before.
void Calibrator::Impl::believeClaim(const Belief& known, const Belief& seen) {
    claim.close();
    const Estimate found = now;                            // Without the claim, so it may contradict its height
    saved = known;
    have_saved = trusted = true;
    height_seen = !(known.info[SIZE][SIZE] > 0);
    checkHeight();
    if (!(saved.info[SIZE][SIZE] > 0) && found.sigma[SIZE] < kUseful.size) saved.add(SIZE, found.mean[SIZE], found.sigma[SIZE]);
    height_seen |= seen.info[SIZE][SIZE] > 0;
    beliefs.assign(1, seen);
    doubt.open = false;
    clearChunk();
    flow.reset();
    solve();
}

/// The motion sensors felt that the phone was turned in its holder.
void Calibrator::Impl::take(const MountTurn& turn) {
    turns = turn.serial;
    turned = turn.t;
    if (pose.valid) home = pose;
    held = turn.kind == MountTurn::Kind::HELD;
    if (held) { claim.restart(); solve(); return; }
    clearChunk();                                          // Half of it was seen before the turn
    ground = calib::GroundSum();
    if (turn.kind == MountTurn::Kind::LOST) {
        // As at the start of a drive: it mostly goes back into the same holder, and the road checks that.
        beliefs.clear();
        trusted = doubt.open = gravity = have_saved = false;
        if (home.valid) claim.open(home);
        flow.reset();
        solve();
        return;
    }
    // Even a good measurement may be wrong, and a weak one may be right: remember both answers.
    const bool   sure = turn.kind == MountTurn::Kind::TURNED;
    const double unsure[calib::UNKNOWNS] = {turn.pitch_sigma, turn.yaw_sigma, turn.roll_sigma, 0.01};
    double by[calib::UNKNOWNS] = {turn.pitch, turn.yaw, turn.roll, 0};
    if (!sure) for (int k = 0; k < SIZE; ++k) if (std::fabs(by[k]) < 1.5 * unsure[k]) by[k] = 0;   // Noise would spoil the comparison
    double old[calib::UNKNOWNS], old_sigma[calib::UNKNOWNS], moved[calib::UNKNOWNS], moved_sigma[calib::UNKNOWNS];
    for (int k = 0; k < calib::UNKNOWNS; ++k) {
        old[k] = now.mean[k];
        old_sigma[k] = std::max(now.sigma[k], k == SIZE ? 0.01 : 0.1 * kDegree);
        moved[k] = old[k] + by[k];
        moved_sigma[k] = std::hypot(old_sigma[k], unsure[k]);
    }
    if (sure) {
        claim.turn(turn.pitch, turn.yaw, turn.roll);
        gravity_pitch += turn.pitch;
        gravity_roll += turn.roll;
        // While nothing was known yet there is nothing to carry on either.
        const bool worth = have_saved || beliefs.size() >= 3;
        if (worth) carryOn(moved, moved_sigma, 0);
        else beliefs.clear();
        flow.reset();
        solve();
        if (!worth) return;
    }
    if (!sure) claim.restart();
    if (std::all_of(by, by + SIZE, [](double v) { return v == 0; })) return;
    doubt = Doubt();
    doubt.open = true;
    doubt.grave = !sure && (std::fabs(by[PITCH]) > 0.5 * kDegree || std::fabs(by[YAW]) > 0.6 * kDegree || std::fabs(by[ROLL]) > 1.6 * kDegree);
    std::copy(sure ? moved : old, (sure ? moved : old) + calib::UNKNOWNS, doubt.here);
    std::copy(sure ? old : moved, (sure ? old : moved) + calib::UNKNOWNS, doubt.there);
    std::copy(sure ? old_sigma : moved_sigma, (sure ? old_sigma : moved_sigma) + calib::UNKNOWNS, doubt.sigma);
}

/// While the car stands or crawls the camera cannot tell which answer is right, for minutes if need be.
/// Hardly anybody has to be warned there, so the position counts as unknown until the road has confirmed one.
void Calibrator::Impl::admitDoubt() {
    if (!doubt.open || !doubt.grave || !pose.valid) return;
    double sigma[calib::UNKNOWNS];
    for (int k = 0; k < calib::UNKNOWNS; ++k) sigma[k] = std::hypot(doubt.sigma[k], doubt.there[k] - doubt.here[k]);
    carryOn(doubt.there, sigma, 0);
    solve();
}

Calibrator::Calibrator() : impl_(new Impl) {}
Calibrator::~Calibrator() = default;
void Calibrator::reset() { impl_.reset(new Impl); }
CameraPose Calibrator::pose() const {
    const Impl& m = *impl_;
    if (!m.claim.isOpen() || m.claim.stepsBack() || m.pose.valid) return m.pose;
    CameraPose p = m.claim.pose();
    p.progress = m.pose.progress;
    return p;
}

void Calibrator::restore(const CameraPose& saved) {
    const auto sane = [](float v, float limit) { return std::isfinite(v) && std::fabs(v) < limit; };
    if (!sane(saved.pitch, 0.5f) || !sane(saved.yaw, 0.5f) || !sane(saved.roll, 0.3f) ||
        !(saved.height > 0.7f && saved.height < 3.0f)) return;
    reset();
    impl_->home = saved;
    impl_->home.valid = true;
    impl_->claim.open(saved);
}

void Calibrator::update(const Image& image, const LaneFinder& finder, const LaneState& lanes,
                        const EgoMotion& ego, const MotionFilter& motion, const Direction* course) {
    Impl& m = *impl_;
    const float used = pose().height;                      // The finder has measured with this one
    const float dt = m.started ? static_cast<float>(image.t - m.last) : 0.0f;
    const uint32_t count = motion.mountTurns();
    if (!m.started) m.turns = count;                       // What happened before does not matter
    else if (count < m.turns) m.turns = 0;                 // The filter began anew
    m.last = image.t;
    m.started = true;
    MountTurn turn;
    while (motion.mountTurn(m.turns, turn)) m.take(turn);
    if (m.held && image.t > m.turned + kLongestHold) {     // The sensors fell silent
        turn = MountTurn();
        turn.serial = m.turns;
        turn.t = image.t;
        m.take(turn);
    }
    if (ego.speed < kNearlyStanding) m.admitDoubt();
    m.level = course != nullptr;
    const Intrinsics& cam = image.cam;
    const bool picture = cam.width > 32 && cam.height > 32 && cam.fx > 0 && cam.fy > 0 &&
                         image.gray.size() >= static_cast<size_t>(cam.width) * static_cast<size_t>(cam.height);
    if (!picture || !(dt > 0 && dt < 0.6f)) { m.flow.reset(); m.claim.pauses(); m.side_known = false; return; }

    float gp, gr;
    if (motion.mountAngles(gp, gr) && std::isfinite(gp) && std::isfinite(gr)) {
        const bool first = !m.gravity;
        m.gravity = true;
        m.gravity_pitch = gp;
        m.gravity_roll = gr;
        if (first) m.solve();
    }
    if (!(ego.speed_sigma < 2 && ego.speed > 4 && std::isfinite(ego.yaw_rate) && std::isfinite(ego.pitch_offset))) {
        m.flow.reset();
        m.claim.pauses();
        m.side_known = false;
        return;
    }
    const float ahead = ego.speed * dt;
    const float bend = std::fabs(ego.yaw_rate) / ego.speed;
    const float pull = std::fabs(ego.yaw_rate) * ego.speed;
    const bool  straight = pull < 0.6f && bend < 1e-3f, gentle = pull < 2 && bend < 2e-3f;
    bool useful = false;

    float u, v, confidence;
    if (course && gentle && ego.speed > 8 && std::isfinite(course->pitch) && std::isfinite(course->yaw)) {
        m.pitch.push_back(course->pitch);
        m.yaw.push_back(course->yaw);
        if (m.claim.isOpen()) m.claim.sees(course->pitch, course->yaw);
        m.side_pull = std::max(m.side_pull, pull);
        useful = true;
    }
    // Vanishing point of the lane borders.
    if (!course && gentle && ego.speed > 8 && image.t > m.turned + kStaleLines &&
        finder.vanishingPoint(u, v, confidence) && confidence > (straight ? 0.3f : 0.5f)) {
        float p, y;
        lanes::aimAt((u - cam.cx) / cam.fx, (v - cam.cy) / cam.fy, m.pose.roll, p, y);
        m.pitch.push_back(p - ego.pitch_offset);
        m.yaw.push_back(y);
        if (m.claim.isOpen()) {
            // Its own roll belongs to the claim.
            lanes::aimAt((u - cam.cx) / cam.fx, (v - cam.cy) / cam.fy, m.claim.pose().roll, p, y);
            m.claim.sees(p - ego.pitch_offset, y);
            // While the claim steps back the finder works with another height.
            if (!m.claim.stepsBack() && std::min(lanes.left.confidence, lanes.right.confidence) > 0.5f)
                m.claim.seesLane(lanes.width, ego.speed > kFast);
        }
        m.side_pull = std::max(m.side_pull, pull);
        useful = true;
    }
    // Drifting inside the lane turns the lane borders against the driving direction.
    if (!course && gentle && lanes.valid && (lanes.left.confidence > 0.5f || lanes.right.confidence > 0.5f)) {
        const float side = 0.5f * (lanes.left.c0 + lanes.right.c0);
        if (!m.side_known || std::fabs(side - m.side_last) > 0.15f + 0.03f * ahead) {
            m.side_known = true;
            m.side_begin = side;
            m.side_way = 0;
        } else {
            m.side_way += ahead;
        }
        m.side_last = side;
    } else {
        m.side_known = false;
    }
    if (straight && lanes.valid && ego.speed > 14 && std::min(lanes.left.confidence, lanes.right.confidence) > 0.6f &&
        m.widths.size() < 2000) {
        m.widths.push_back(lanes.width / used);
        if (ego.speed > kFast) m.fast_widths.push_back(lanes.width / used);
    }

    // Texture of the road.
    if (std::fabs(ego.yaw_rate) < 0.12f) {
        // Patches are only found again if the pitch is about right: try others at the start.
        constexpr float kTry[] = {0, 2, -2, 4, -4, 6, -6};
        constexpr int   kTries = static_cast<int>(sizeof kTry / sizeof *kTry);
        const bool search = m.beliefs.size() < 3 && (!m.have_saved || m.misses >= kLoyal);
        Estimate known = search && m.have_saved ? calib::combine(m.start(), {}) : m.now;         // As if there was no old position
        if (m.have_saved && !m.height_seen) known.sigma[SIZE] = kUnsureHeight;                   // The road must be free to contradict
        CameraPose guess = m.pose;
        if (search && m.pitch.size() >= 3) {
            // The borders of the lane tell where to look before the first chunk is complete.
            guess.pitch = static_cast<float>(median(m.pitch));
            guess.yaw = static_cast<float>(median(m.yaw));
        } else if (search) {
            guess.pitch = static_cast<float>(known.mean[PITCH] + kTry[m.attempt] * kDegree);
        }
        if (differs(guess, m.view)) m.view = guess;
        const bool rough = known.sigma[SIZE] > 0.06 || known.sigma[PITCH] > 0.5 * kDegree;
        if (m.flow.update(image, m.view, ego.pitch_offset, ahead, ego.yaw_rate * dt, rough ? 0.3f : 0.15f, m.shifts)) {
            const bool fits = m.ground.add(m.shifts, m.view, known);
            if (!fits && search) m.attempt = (m.attempt + 1) % kTries;
            if (!search) m.misses = fits ? 0 : m.misses + 1;
            useful |= fits;
        }
        if (m.claim.isOpen()) m.claim.compares(image, ego.pitch_offset, ahead, ego.yaw_rate * dt);
    } else {
        m.flow.reset();
        m.claim.pauses();
    }
    Belief known, seen;
    if (m.pose.valid) m.claim.close();                     // The road alone was faster
    else if (m.claim.isOpen() && !m.held && m.claim.confirmed(known, seen)) { m.believeClaim(known, seen); return; }

    if (useful) m.chunk_time += dt;
    if (m.chunk_time >= kChunk) m.finishChunk();
}

} // namespace miles
