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
constexpr double kUsualHeight = 1.25;        // m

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
    int               attempt = 0;           ///< Which pitch angle to try for the patches
    std::vector<Belief> beliefs;             ///< Oldest first
    std::vector<float>  widths;              ///< Lane widths divided by the camera height
    CameraPose saved;
    bool       have_saved = false;

    Time       last = 0;
    bool       started = false;
    bool       gravity = false;
    float      gravity_pitch = 0, gravity_roll = 0;
    Estimate   now;
    CameraPose pose;

    Impl() { solve(); }
    Belief start() const;
    void   finishChunk();
    void   solve();
    Belief savedBelief() const;
    bool   moved(int k, size_t count, double limit, double share) const;
    size_t chunksSinceMove() const;
};

/// What is known before the first metre.
Belief Calibrator::Impl::start() const {
    Belief b;
    b.add(PITCH, gravity ? gravity_pitch : 0.0, (gravity ? 2.5 : 6.0) * kDegree);
    b.add(YAW, 0, 5 * kDegree);
    b.add(ROLL, gravity ? gravity_roll : 0.0, (gravity ? 1.5 : 2.5) * kDegree);
    b.add(SIZE, std::log(kUsualHeight), 0.12);
    if (widths.size() > 100) {
        // Lanes differ in width between countries and roads, so this counts little.
        std::vector<float> w = widths;
        b.add(SIZE, std::log(3.5 / median(w)), 0.10);
    }
    return b;
}

Belief Calibrator::Impl::savedBelief() const {
    Belief b;
    b.add(PITCH, saved.pitch, 0.3 * kDegree);
    b.add(YAW, saved.yaw, 0.3 * kDegree);
    b.add(ROLL, saved.roll, 0.6 * kDegree);
    b.add(SIZE, std::log(saved.height), 0.04);
    return b;
}

void Calibrator::Impl::solve() {
    std::vector<Belief> all = beliefs;
    if (have_saved) all.push_back(savedBelief());
    now = calib::combine(start(), all);
    pose.pitch  = static_cast<float>(now.mean[PITCH]);
    pose.yaw    = static_cast<float>(now.mean[YAW]);
    pose.roll   = static_cast<float>(now.mean[ROLL]);
    pose.height = static_cast<float>(std::exp(now.mean[SIZE]));

    // How much of the needed accuracy is reached, and has enough road been seen?
    const auto part = [&](int k, double sigma) { return std::min(1.0, sigma * sigma / (now.sigma[k] * now.sigma[k])); };
    const size_t needed = have_saved ? 3 : 12;
    const double seen = std::min(1.0, static_cast<double>(beliefs.size()) / static_cast<double>(needed));
    const double sure = std::min({part(PITCH, 0.14 * kDegree), part(YAW, 0.16 * kDegree), part(SIZE, 0.05), part(ROLL, 0.9 * kDegree)});
    pose.progress = static_cast<float>(std::min(seen, sure));
    pose.valid = pose.progress >= 0.999f;
    if (pose.valid) pose.progress = 1;
}

/// True if the last `count` chunks agree about the unknown `k` but are off by more than `limit`.
/// `share` of them is enough.
bool Calibrator::Impl::moved(int k, size_t count, double limit, double share) const {
    if (beliefs.size() < count) return false;
    const std::vector<Belief> late(beliefs.end() - static_cast<long>(count), beliefs.end());
    std::vector<Belief> early(beliefs.begin(), beliefs.end() - static_cast<long>(count));
    if (early.size() < 3 && !have_saved) return false;
    if (have_saved) early.push_back(savedBelief());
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
        const size_t fresh = chunksSinceMove();
        if (fresh > 0) {
            beliefs.erase(beliefs.begin(), beliefs.end() - static_cast<long>(fresh));
            have_saved = false;
            widths.clear();
            flow.reset();
        }
        solve();
        attempt = 0;
    }
    pitch.clear(); yaw.clear();
    ground = calib::GroundSum();
    chunk_time = 0;
    side_pull = 0;
    side_known = false;
    side_way = 0;
}

Calibrator::Calibrator() : impl_(new Impl) {}
Calibrator::~Calibrator() = default;
void Calibrator::reset() { impl_.reset(new Impl); }
CameraPose Calibrator::pose() const { return impl_->pose; }

void Calibrator::restore(const CameraPose& saved) {
    const auto sane = [](float v, float limit) { return std::isfinite(v) && std::fabs(v) < limit; };
    if (!sane(saved.pitch, 0.5f) || !sane(saved.yaw, 0.5f) || !sane(saved.roll, 0.3f) ||
        !(saved.height > 0.7f && saved.height < 3.0f)) return;
    reset();
    impl_->saved = saved;
    impl_->have_saved = true;
    impl_->solve();
}

void Calibrator::update(const Image& image, const LaneFinder& finder, const LaneState& lanes,
                        const EgoMotion& ego, const MotionFilter& motion) {
    Impl& m = *impl_;
    const float dt = m.started ? static_cast<float>(image.t - m.last) : 0.0f;
    m.last = image.t;
    m.started = true;
    const Intrinsics& cam = image.cam;
    const bool picture = cam.width > 32 && cam.height > 32 && cam.fx > 0 && cam.fy > 0 &&
                         image.gray.size() >= static_cast<size_t>(cam.width) * static_cast<size_t>(cam.height);
    if (!picture || !(dt > 0 && dt < 0.6f)) { m.flow.reset(); m.side_known = false; return; }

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
        m.side_known = false;
        return;
    }
    const float ahead = ego.speed * dt;
    const float bend = std::fabs(ego.yaw_rate) / ego.speed;
    const float pull = std::fabs(ego.yaw_rate) * ego.speed;
    const bool  straight = pull < 0.6f && bend < 1e-3f, gentle = pull < 2 && bend < 2e-3f;
    bool useful = false;

    // Vanishing point of the lane borders.
    float u, v, confidence;
    if (gentle && ego.speed > 8 && finder.vanishingPoint(u, v, confidence) && confidence > (straight ? 0.3f : 0.5f)) {
        float p, y;
        lanes::aimAt((u - cam.cx) / cam.fx, (v - cam.cy) / cam.fy, m.pose.roll, p, y);
        m.pitch.push_back(p - ego.pitch_offset);
        m.yaw.push_back(y);
        m.side_pull = std::max(m.side_pull, pull);
        useful = true;
    }
    // Drifting inside the lane turns the lane borders against the driving direction.
    if (gentle && lanes.valid && (lanes.left.confidence > 0.5f || lanes.right.confidence > 0.5f)) {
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
        m.widths.size() < 2000) m.widths.push_back(lanes.width / m.pose.height);

    // Texture of the road.
    if (std::fabs(ego.yaw_rate) < 0.12f) {
        const bool rough = m.now.sigma[SIZE] > 0.06 || m.now.sigma[PITCH] > 0.5 * kDegree;
        // Patches are only found again if the pitch is about right: try others at the start.
        constexpr float kTry[] = {0, 2, -2, 4, -4, 6, -6};
        constexpr int   kTries = static_cast<int>(sizeof kTry / sizeof *kTry);
        CameraPose guess = m.pose;
        if (m.beliefs.size() < 3 && !m.have_saved) guess.pitch += kTry[m.attempt] * static_cast<float>(kDegree);
        if (m.flow.update(image, guess, ego.pitch_offset, ahead, ego.yaw_rate * dt, rough ? 0.3f : 0.15f, m.shifts)) {
            const bool fits = m.ground.add(m.shifts, guess, m.now);
            if (!fits) m.attempt = (m.attempt + 1) % kTries;
            useful |= fits;
        }
    } else {
        m.flow.reset();
    }

    if (useful) m.chunk_time += dt;
    if (m.chunk_time >= kChunk) m.finishChunk();
}

} // namespace miles
