#include "road_user.hpp"
#include <algorithm>
#include <cmath>

namespace miles {

/// Measured against the radar: 1.3 % error in the width at a score of 0.8, 4 % at 0.4, 8 % at 0.25.
float boxDoubt(float score) { return std::clamp(std::pow(0.8f / std::max(0.05f, score), 1.6f), 1.0f, 5.0f); }

namespace {

/// Usual size of a kind of road user as the detector frames it, seen from
/// behind or in front. Spreads are relative.
struct Kind {
    float width, width_spread, height, height_spread, length;
    float corner;                          ///< The outline is seen this far beyond the near end, as ends are rounded [m]
    float overhang;                        ///< The wheels touch the road this far beyond the near end [m]
    float agility;                         ///< Typical change of speed [m/s²]
};
constexpr Kind kKinds[] = {
    {1.83f, 0.08f, 1.48f, 0.10f,  4.4f, 0.50f, 0.5f, 2.0f},      // car
    {2.25f, 0.15f, 2.60f, 0.35f,  8.0f, 0.10f, 0.5f, 1.2f},      // truck: from pick-up to lorry
    {2.50f, 0.10f, 3.00f, 0.12f, 11.0f, 0.10f, 0.5f, 1.2f},      // bus
    {0.80f, 0.30f, 1.55f, 0.10f,  2.1f, 0.00f, 0.3f, 2.0f},     // motorcycle with rider
    {0.65f, 0.45f, 1.70f, 0.12f,  1.7f, 0.00f, 0.3f, 1.0f},     // bicycle with rider
    {0.55f, 0.35f, 1.50f, 0.22f,  0.4f, 0.00f, 0.0f, 0.7f},     // person, from small child to tall man
};
const Kind& kind(ObjClass c) { return kKinds[static_cast<size_t>(c)]; }

bool vehicle(ObjClass c) { return c == ObjClass::CAR || c == ObjClass::TRUCK || c == ObjClass::BUS; }
bool twoWheels(ObjClass c) { return c == ObjClass::MOTORCYCLE || c == ObjClass::BICYCLE; }

constexpr double kPushMemory    = 1.5;     ///< How long somebody keeps braking or accelerating [s]
constexpr double kCalm          = 0.7;     ///< Share of the usual changes of speed while the boxes show nothing special,
constexpr double kSudden        = 3.0;     ///< and how many times the usual while several cues together say that it changes
constexpr double kTogether      = 1.0;     ///< Sum of the lasting misfits from which that is so [sigmas]. A cue counts at most 1: none can do it alone
constexpr double kLeanTime      = 0.3;     ///< How long a misfit lasts to count [s]
constexpr double kJolt          = 0.7;     ///< Changes of speed within a moment, against those that last
constexpr double kSlopeWay      = 120.0;   ///< The slope of the road stays similar for that way [m],
constexpr double kSlopeTime     = 30.0;    ///< and at standstill, where others move over it, for that time [s]
constexpr double kTightHill     = 2000.0;  ///< Radius of dips and hilltops, seldom smaller outside towns [m]
constexpr double kOverhead      = 1.5;     ///< Largest height over our plane that a hill explains: signs and bridges hang higher [m]
constexpr double kUsualSpeed    = 20.0;    ///< Assumed while the own speed is unknown [m/s]
constexpr double kNod           = 0.0010;  ///< Pitching of the car from picture to picture [rad]
constexpr double kContactError  = 0.35;    ///< Where below the vehicle the detector sees the ground [m]
constexpr double kHeightError   = 0.05;    ///< Of the camera height, relative
constexpr double kSeatError     = 0.04;    ///< How high above the road the lower edge of its boxes is, one vehicle against another [m]
constexpr double kDarkSeat      = 0.12;    ///< At night the wheels are black on black: the boxes end at the bumper [m]
constexpr double kDarkSeatError = 0.08;
constexpr double kDarkWander    = 1.25;    ///< At night the slow errors of the width are that much larger
constexpr double kDarkRoof      = 0.20;    ///< and the height tells little: often only the band with the lamps is seen
constexpr double kDarkRoofError = 2.5;     ///< As kRoofError, from picture to picture
constexpr double kSameBuild     = 0.5;     ///< Correlation of width and height: large cars are both
constexpr double kSizeWalk      = 0.004;   ///< Relative change of the visible size per square root second
constexpr float  kUsefulPitch   = 0.02f;   ///< Up to this uncertainty the ground tells which side of a vehicle is seen [rad]
constexpr double kOutlier       = 3.0;     ///< Beyond this many sigmas a measurement loses weight
constexpr double kStrange       = 3.5;     ///< Beyond this many a box has not grown but frames something else
constexpr int    kStrangeLooks  = 3;       ///< In a row, then that is what we follow
constexpr double kApproaching   = 6.0;     ///< What comes closer this fast may well do so even faster [m/s]
constexpr double kHiddenMargin  = 1.0;     ///< A partly hidden vehicle must stick out this many sigmas before its size counts
constexpr double kJump          = 3.0;     ///< Beyond this many sigmas from what the rest of the box says, a size has jumped alone
constexpr double kWithIt        = 0.7;     ///< Share of that which is enough when the other size has jumped
constexpr int    kJumpLooks     = 5;       ///< In a row, then it stays like that
constexpr double kWander        = 0.018;   ///< Slow error of the width of a clear box, relative,
constexpr double kWanderTime    = 1.0;     ///< and how long it stays alike [s]
constexpr double kUnrestMemory  = 0.9;     ///< Weight of the boxes before when learning how much they jump
constexpr double kLargestUnrest = 9.0;     ///< Against the usual variance
constexpr double kRoofError     = 1.4;     ///< Errors of the height of a vehicle against those of its width
constexpr float  kVoteMemory    = 0.92f;   ///< Weight of the kinds seen before against the new one
constexpr float  kEdgeSpread    = 0.13f;   ///< Usual error of an edge when finding a vehicle again, share of the size
constexpr float  kLargestJump   = 0.6f;    ///< Of the size in the picture between two sightings, natural logarithm
constexpr float  kBonnetHides   = 0.20f;   ///< Below this slope the own bonnet may hide the wheels

double sq(double v) { return v * v; }
double tallError(ObjClass c, bool dark) { return !vehicle(c) ? 1 : dark ? kDarkRoofError : kRoofError; }
/// Slow errors of the width and the height of a box, as shares.
double wideWander(ObjClass c, bool dark, float score) { return kWander * (vehicle(c) && dark ? kDarkWander : 1) * boxDoubt(score); }
double tallWander(ObjClass c, bool dark, float score) { return vehicle(c) && dark ? kDarkRoof : tallError(c, false) * kWander * boxDoubt(score); }

} // namespace

RoadUser::RoadUser(uint32_t id, Time t, const Sighting& s, const Conditions& around)
    : id_(id), born_(t), begun_(t), seen_(t), sized_(t), now_(t), cls_(s.detection.cls),
      camera_height_(around.camera_height), pitch_sigma_(around.pitch_sigma) {
    begin(s, around);
    measure(s, around);
}

/// Forgets everything but this sighting.
void RoadUser::begin(const Sighting& s, const Conditions& around) {
    begun_ = now_;
    looks_ = strange_ = 0;
    lean_ = {};
    jumped_ = {};
    unrest_ = 1;
    z_ = {};
    p_ = {};
    resize(s);
    dark_ = s.detection.dark;
    p_[GROUND][GROUND] = groundVariance();
    p_[SEAT][SEAT] = sq(kHeightError * camera_height_) + sq(dark_ ? kDarkSeatError : kSeatError);
    p_[WIDE_ERROR][WIDE_ERROR] = sq(wideWander(cls_, dark_, s.detection.score));
    p_[TALL_ERROR][TALL_ERROR] = sq(tallWander(cls_, dark_, s.detection.score));
    // Nothing is known about the movement: standing, oncoming or driving along.
    const double x = std::exp(z_[DIST]);
    p_[RATE][RATE] = sq(std::min(1.0, std::max(5.0, 0.8 * around.speed) / x));
    p_[PUSH][PUSH] = sq(kind(cls_).agility / x);
    bearing_ = (s.left + s.right) / 2;
    drift_ = 0;
    pbb_ = static_cast<float>(sq(0.3 * (s.right - s.left) + s.noise));
    pbd_ = 0;
    pdd_ = static_cast<float>(sq(3.0 / x));
}

/// (Re)starts size and distance from what is usual for the kind.
void RoadUser::resize(const Sighting& s) {
    const Kind& k = kind(cls_);
    for (State i : {DIST, WIDTH, HEIGHT}) for (int j = 0; j < N; ++j) p_[i][static_cast<size_t>(j)] = p_[static_cast<size_t>(j)][i] = 0;
    z_[HEIGHT] = std::log(k.height);
    p_[HEIGHT][HEIGHT] = sq(k.height_spread);
    if (turned_) {                         // width = some part of the length
        z_[WIDTH] = std::log(0.8 * k.length);
        p_[WIDTH][WIDTH] = sq(0.5);
    } else {
        z_[WIDTH] = std::log(k.width);
        p_[WIDTH][WIDTH] = sq(k.width_spread);
        p_[WIDTH][HEIGHT] = p_[HEIGHT][WIDTH] = kSameBuild * k.width_spread * k.height_spread;
    }
    const double tall = std::max(1e-3f, s.bottom - s.top), wide = std::max(1e-3f, s.right - s.left);
    z_[DIST] = turned_ || !vehicle(cls_) ? z_[HEIGHT] - std::log(tall) : z_[WIDTH] - std::log(wide);
    p_[DIST][DIST] = 1.0;                  // open: the measurement that follows decides
}

float RoadUser::depthShare() const {
    if (turned_) return 1;
    const float d = x();
    return d / (d + kind(cls_).length);
}

/// Height of the lens above the lower edge that its boxes usually have.
double RoadUser::lens() const { return camera_height_ - (dark_ && vehicle(cls_) ? kDarkSeat : 0); }

/// How far the ground contact may usually be off, as a slope: pose, hills, shadows below the vehicle.
double RoadUser::groundVariance() const {
    return sq(pitch_sigma_) + sq(kContactError * camera_height_ * std::exp(-2 * z_[DIST]));
}

void RoadUser::predict(Time t, const Conditions& around) {
    const double dt = std::clamp(t - now_, 0.0, 2.0);
    now_ = t;
    camera_height_ = around.camera_height;
    pitch_sigma_ = around.pitch_sigma;
    if (dt <= 0) return;
    const double x = std::exp(z_[DIST]);
    const double own = around.speed_known ? -around.accel / x : 0;
    const double rate = z_[RATE], total = z_[PUSH] + own, keep = std::exp(-dt / kPushMemory);
    const double grow = std::max(0.2, 1 + rate * dt + total * dt * dt / 2);     // new distance / old distance
    const double turn = std::tan(std::clamp(around.yaw_rate * dt, -0.5, 0.5));

    std::array<Row, N> f{};
    for (int i = 0; i < N; ++i) f[static_cast<size_t>(i)][static_cast<size_t>(i)] = 1;
    f[DIST][RATE] = dt / grow;
    f[DIST][PUSH] = dt * dt / 2 / grow;
    f[RATE][DIST] = -own * dt / grow;
    f[RATE][RATE] = 1 / grow - (rate + total * dt) * dt / sq(grow);
    f[RATE][PUSH] = dt / grow - (rate + total * dt) * dt * dt / 2 / sq(grow);
    f[PUSH][PUSH] = keep / grow;
    const double tilt = std::exp(-dt * (1 / kSlopeTime + (around.speed_known ? around.speed : kUsualSpeed) / kSlopeWay));
    f[GROUND][GROUND] = tilt;
    const double same = std::exp(-dt / kWanderTime);
    f[WIDE_ERROR][WIDE_ERROR] = f[TALL_ERROR][TALL_ERROR] = same;

    z_[DIST] += std::log(grow) + std::log(std::max(0.5, 1 + bearing_ * turn));
    z_[RATE] = (rate + total * dt) / grow;
    z_[PUSH] *= keep / grow;
    z_[GROUND] *= tilt;
    z_[WIDE_ERROR] *= same;
    z_[TALL_ERROR] *= same;
    push_ = static_cast<float>(z_[PUSH] + own / grow);

    std::array<Row, N> a{}, b{};
    for (size_t i = 0; i < N; ++i) for (size_t j = 0; j < N; ++j) for (size_t k = 0; k < N; ++k) a[i][j] += f[i][k] * p_[k][j];
    for (size_t i = 0; i < N; ++i) for (size_t j = 0; j < N; ++j) for (size_t k = 0; k < N; ++k) b[i][j] += a[i][k] * f[j][k];
    p_ = b;
    double together = 0;
    for (double l : lean_) together += std::clamp(l, -1.0, 1.0);
    const double agility = kind(cls_).agility / x, sudden = std::fabs(together) > kTogether ? kSudden : kCalm;
    p_[PUSH][PUSH] += sq(sudden * agility) * (1 - keep * keep);
    p_[RATE][RATE] += sq(kJolt * sudden * agility) * dt + (around.speed_known ? 0 : sq(1.0 / x) * dt);
    p_[WIDTH][WIDTH] += sq(kSizeWalk) * dt;
    p_[HEIGHT][HEIGHT] += sq(kSizeWalk) * dt;
    p_[GROUND][GROUND] += groundVariance() * (1 - tilt * tilt);
    const double fresh = std::max(1.0, unrest_) * (1 - same * same);
    p_[WIDE_ERROR][WIDE_ERROR] += sq(wideWander(cls_, dark_, score_)) * fresh;
    p_[TALL_ERROR][TALL_ERROR] += sq(tallWander(cls_, dark_, score_)) * fresh;

    // Sideways: the same scaling by the distance, plus the turn of the own car.
    const float g = static_cast<float>(grow), d = static_cast<float>(dt);
    const float moved = (bearing_ + drift_ * d) / g, tn = static_cast<float>(turn);
    bearing_ = (moved - tn) / std::max(0.2f, 1 + moved * tn);
    drift_ /= g;
    const float q = static_cast<float>(sq(1.0 / x));                             // 1 m/s in one second
    pbb_ = (pbb_ + 2 * d * pbd_ + d * d * pdd_) / (g * g) + q * d * d * d / 3;
    pbd_ = (pbd_ + d * pdd_) / (g * g) + q * d * d / 2;
    pdd_ = pdd_ / (g * g) + q * d;
}

/// Variance of a measured number, with what is not known about the state.
double RoadUser::spread(const Row& h, double variance) const {
    for (size_t i = 0; i < N; ++i) for (size_t j = 0; j < N; ++j) variance += h[i] * p_[i][j] * h[j];
    return std::max(1e-12, variance);
}

/// How many sigmas a measured number is off.
double RoadUser::misfit(const Row& h, double innovation, double variance) const { return std::fabs(innovation) / std::sqrt(spread(h, variance)); }

/// Kalman update with one number.
void RoadUser::correct(const Row& h, double innovation, double variance) {
    Row ph{};
    double s = 0;
    for (size_t i = 0; i < N; ++i) {
        for (size_t j = 0; j < N; ++j) ph[i] += p_[i][j] * h[j];
        s += h[i] * ph[i];
    }
    const double total = std::max(s + variance, sq(innovation / kOutlier));
    if (!(total > 1e-12) || !std::isfinite(innovation)) return;
    for (size_t i = 0; i < N; ++i) z_[i] += ph[i] / total * innovation;
    for (size_t i = 0; i < N; ++i) for (size_t j = 0; j < N; ++j) p_[i][j] -= ph[i] * ph[j] / total;
}

void RoadUser::vote(const Sighting& s) {
    for (float& v : votes_) v *= kVoteMemory;
    votes_[static_cast<size_t>(s.detection.cls)] += s.detection.score;
    score_ = hits_ == 0 ? s.detection.score : score_ + 0.2f * (s.detection.score - score_);
}

/**
 * True if a vehicle shows its side. Notes how much of its size is missing.
 *
 * A box too wide for its height is either a vehicle across the road or one of
 * which the detector found only a part, mostly the rear lamps in the dark: these
 * still tell the width. The ground decides, as the two are far apart in distance.
 * A box too narrow is a car half hidden by another one, or a single lamp.
 */
bool RoadUser::judgeShape(const Sighting& s, const Conditions& around) {
    lost_width_ = lost_height_ = 0;
    if (!vehicle(cls_) || !s.whole()) return turned_;
    const Kind& k = kind(cls_);
    float lo, hi;
    rear(s, lo, hi);
    const double wide = std::max(1e-3f, hi - lo), tall = std::max(1e-3f, s.bottom - s.top);
    const double flat = std::log(wide / tall * k.height / k.width), usual = 2 * std::hypot(k.width_spread, k.height_spread);
    const double by_width = k.width / wide, by_ground = lens() / std::max(1e-3f, s.bottom) - k.overhang;
    bool side;
    if (around.pitch_sigma < kUsefulPitch) side = flat > (turned_ ? 0.5 : 1.0) * usual && by_ground > (turned_ ? 1.25 : 1.5) * by_width;
    else side = flat > (turned_ ? 1.0 : 1.8) * usual;
    // Of a vehicle that we know only what is smaller than before is missing. If the other one has grown, the box took in more.
    const double outline = std::exp(z_[DIST]) + k.corner, wider = std::log(wide * outline) - z_[WIDTH], lower = z_[HEIGHT] - std::log(tall * outline);
    if (!side && flat > usual && (looks_ == 0 || lower > wider)) lost_height_ = tall * (std::exp(flat) - 1);
    if (flat < -1.6 * usual && (looks_ == 0 || wider < lower)) lost_width_ = wide * (std::exp(-flat) - 1);
    return side;
}

/// Sides of the near end. Beside us the box also shows the flank, up to the far end.
void RoadUser::rear(const Sighting& s, float& lo, float& hi) const {
    const float share = depthShare();
    lo = s.left > 0 ? s.left / share : s.left;
    hi = s.right < 0 ? s.right / share : s.right;
}

void RoadUser::measure(const Sighting& s, const Conditions& around) {
    vote(s);
    dark_ = s.detection.dark;
    // A new kind or another side in view means another size.
    const auto best = std::max_element(votes_.begin(), votes_.end());
    const ObjClass cls = static_cast<ObjClass>(best - votes_.begin());
    const bool renamed = cls != cls_ && *best > 2 * votes_[static_cast<size_t>(cls_)];
    if (renamed) cls_ = cls;
    const bool side = judgeShape(s, around);
    turning_ = side == turned_ ? 0 : turning_ + 1;             // one odd box does not turn a vehicle round
    if (renamed || hits_ == 0 || turning_ >= kStrangeLooks) { turned_ = side; turning_ = 0; resize(s); }

    ++looks_;
    strange_ = measureRange(s) ? 0 : strange_ + 1;
    if (strange_ >= kStrangeLooks) { begin(s, around); ++looks_; measureRange(s); }
    measureSide(s);
    if (s.bottom_edge != Sighting::CUT) seat_ = s.bottom - static_cast<float>(lens()) / (x() + kind(cls_).overhang);
    const float outline = x() + kind(cls_).corner;
    float lo, hi;
    rear(s, lo, hi);
    wide_share_ = lost_width_ > 0 ? std::clamp((hi - lo) * outline / width(), 0.2f, 1.0f) : 1;
    tall_share_ = lost_height_ > 0 ? std::clamp((s.bottom - s.top) * outline / height(), 0.2f, 1.0f) : 1;
    seen_ = now_;
    box_ = s.detection.box;
    at_border_ = s.detection.truncated;
    cut_side_ = (s.right_edge == Sighting::CUT) - (s.left_edge == Sighting::CUT);
    ++hits_;
}

/// Everything that a box tells about the distance: how much larger or lower it is than expected, and what that depends on.
RoadUser::Told RoadUser::tell(const Sighting& s) const {
    Told told{};
    const double x = std::exp(z_[DIST]), at = x + kind(cls_).corner, wheels = x + kind(cls_).overhang;
    // Size in the picture = size / distance of the outline.
    const auto size = [&](Clue& c, State what, State error, double seen, double noise, bool complete) {
        c.seen = true;
        c.complete = complete;
        c.off = std::log(seen) - (z_[what] + z_[error] - std::log(at));
        c.h[what] = c.h[error] = 1;
        c.h[DIST] = -x / at;
        // Against the expected size: against the seen one, boxes that are too large would count more.
        c.noise = noise / sq(seen / std::exp(c.off));
    };
    float lo, hi;
    rear(s, lo, hi);
    if (s.widthSeen() && hi - lo > 1e-4f) {
        const double flank = std::fabs(lo - s.left) + std::fabs(hi - s.right);
        size(told[WIDE], WIDTH, WIDE_ERROR, hi - lo, 2 * sq(s.noise) + sq(0.15 * flank),
             s.left_edge == Sighting::CLEAR && s.right_edge == Sighting::CLEAR && lost_width_ <= 0);
    }
    if (s.heightSeen() && s.bottom - s.top > 1e-4f)
        size(told[TALL], HEIGHT, TALL_ERROR, s.bottom - s.top, 2 * sq(tallError(cls_, dark_) * s.noise),
             s.top_edge == Sighting::CLEAR && s.bottom_edge == Sighting::CLEAR && lost_height_ <= 0);
    if (s.bottom_edge == Sighting::CLEAR) {
        Clue& c = told[LOW];
        const double slope = (lens() - z_[SEAT]) / wheels;
        c.seen = c.complete = true;
        c.off = s.bottom - (slope + z_[GROUND]);
        c.h[DIST] = -slope * x / wheels;
        c.h[GROUND] = 1;
        c.h[SEAT] = -1 / wheels;
        c.noise = sq(s.noise) + sq(0.5 * lost_height_) + sq(kNod);
        if (s.bottom > kBonnetHides) c.noise += sq(0.3 * s.bottom);
    }
    return told;
}

/// What comes closer is wider, higher and lower down in the picture. If only one of these changes at once, the box frames
/// something beside the vehicle too, or no longer all of it.
bool RoadUser::alone(const Told& told, Cue c, double share) const {
    const Clue& a = told[c];
    if (!a.seen || misfit(a.h, a.off, a.noise) < share * kJump) return false;
    for (const Clue& o : told) {
        if (&o == &a || !o.complete) continue;
        // Both as shares of the distance: then their difference no longer depends on it.
        const double mine = 1 / a.h[DIST], its = 1 / o.h[DIST];
        Row h{};
        for (size_t i = 0; i < N; ++i) h[i] = mine * a.h[i] - its * o.h[i];
        const double closer = mine * a.off, other = its * o.off;
        if (std::fabs(other) < 0.5 * std::fabs(closer) && misfit(h, closer - other, sq(mine) * a.noise + sq(its) * o.noise) > share * kJump) return true;
    }
    return false;
}

/// False if the box has suddenly got another size.
bool RoadUser::measureRange(const Sighting& s) {
    bool fits = true;
    const double fresh = 1 - std::exp(-(now_ - seen_) / kLeanTime);
    const auto lean = [&](Cue c, const Clue& q, double variance) {
        lean_[c] += fresh * (std::clamp(q.off / std::sqrt(spread(q.h, variance)), -3.0, 3.0) - lean_[c]);
    };
    // A size that jumped alone is not used, the rest of the box is. If it stays like that, it is learned anew.
    std::array<bool, CUES> skip{};
    if (vehicle(cls_)) {
        const Told told = tell(s);
        const bool wide = alone(told, WIDE, 1), tall = alone(told, TALL, 1);
        const bool both = (wide && alone(told, TALL, kWithIt)) || (tall && alone(told, WIDE, kWithIt));
        for (const Cue c : {WIDE, TALL}) {
            const State size = c == WIDE ? WIDTH : HEIGHT;
            jumped_[c] = both || (c == WIDE ? wide : tall) ? jumped_[c] + 1 : 0;
            skip[c] = jumped_[c] > 0 && jumped_[c] < kJumpLooks;
            if (jumped_[c] < kJumpLooks) continue;
            p_[size][size] += sq(told[c].off);
            jumped_[c] = 0;
        }
    }
    for (const Cue cue : {WIDE, TALL}) {
        Clue c = tell(s)[cue];
        if (!c.seen || skip[cue]) continue;
        const double variance = c.noise * std::max(1.0, unrest_);
        // Of a vehicle that is not seen completely the size is at least that much. Only what sticks out clearly counts:
        // taking every error to one side and none to the other would look like coming closer.
        if (!c.complete) c.off -= kHiddenMargin * std::sqrt(spread(c.h, variance));
        if (c.off < 0 && !c.complete) continue;
        // Unless it is coming closer already: then it brakes harder than we thought, and to begin anew would take the time
        // that is left.
        const bool harder = c.off > 0 && -vx() > kApproaching;
        if (misfit(c.h, c.off, variance) > kStrange && !harder) { fits = false; continue; }
        // Not for persons: arms and legs swing at every step, and there the time is short.
        if (vehicle(cls_)) unrest_ += (1 - kUnrestMemory) * (std::min(sq(misfit(c.h, c.off, c.noise)), kLargestUnrest) - unrest_);
        lean(cue, c, variance);
        correct(c.h, c.off, variance);
        sized_ = now_;
    }
    const Clue c = tell(s)[LOW];
    if (c.seen) {
        lean(LOW, c, c.noise);
        correct(c.h, c.off, c.noise);
    }
    return fits;
}

void RoadUser::measureSide(const Sighting& s) {
    const float half = width() / (x() + kind(cls_).corner) / 2;
    float lo, hi;
    rear(s, lo, hi);
    float middle = (lo + hi) / 2, noise = s.noise + 0.5f * static_cast<float>(lost_width_);
    if (s.left_edge != Sighting::CLEAR && s.right_edge != Sighting::CLEAR) return;
    if (s.left_edge != Sighting::CLEAR)  { middle = hi - half; noise = 0.1f * half + s.noise; }
    if (s.right_edge != Sighting::CLEAR) { middle = lo + half; noise = 0.1f * half + s.noise; }
    const float innovation = middle - bearing_;
    const float total = std::max(pbb_ + noise * noise, static_cast<float>(sq(innovation / kOutlier)));
    const float kb = pbb_ / total, kd = pbd_ / total;
    bearing_ += kb * innovation;
    drift_ += kd * innovation;
    pdd_ -= kd * pbd_;
    pbd_ -= kb * pbd_;
    pbb_ -= kb * pbb_;
}

Sighting RoadUser::expected() const {
    Sighting s;
    s.detection.cls = cls_;
    const float share = depthShare(), outline = x() + kind(cls_).corner, half = wide_share_ * width() / outline / 2;
    s.left = bearing_ - half;
    s.right = bearing_ + half;
    if (s.left > 0) s.left *= share;
    if (s.right < 0) s.right *= share;
    s.bottom = static_cast<float>(lens()) / (x() + kind(cls_).overhang) + seat_;
    s.top = s.bottom - tall_share_ * height() / outline;
    return s;
}

float RoadUser::mismatch(const Sighting& s) const {
    const ObjClass other = s.detection.cls;
    const bool alike = vehicle(other) == vehicle(cls_);
    if (!alike && !twoWheels(other) && !twoWheels(cls_)) return kInf;      // nobody on foot becomes a car
    float sum = (alike ? 0.0f : 6.0f) + (other == cls_ ? 0.0f : 1.0f);

    // Every edge may be off by a share of the size, plus what the filter does not know yet.
    const Sighting e = expected();
    const float wide = std::max(1e-3f, e.right - e.left), tall = std::max(1e-3f, e.bottom - e.top);
    if (s.widthSeen() && s.heightSeen() && std::fabs(std::log((s.bottom - s.top) / tall)) > kLargestJump &&
        std::fabs(std::log((s.right - s.left) / wide)) > kLargestJump) return kInf;
    const float size = static_cast<float>(p_[WIDTH][WIDTH] + p_[DIST][DIST] - 2 * p_[WIDTH][DIST]);
    const float loose = kEdgeSpread * kEdgeSpread;
    const float edge = s.noise * s.noise, side = loose * wide * wide + edge, up = loose * tall * tall + edge;
    const float across = side + pbb_ + size * wide * wide / 4;
    const float nod = static_cast<float>(sq(kNod)), high = up + nod + size * tall * tall / 4;
    int clear = 0, used = 0;
    // `beyond`: how far the visible part reaches over the expected edge. Where the edge
    // is hidden the vehicle goes on behind it, so only reaching over speaks against it.
    auto add = [&](Sighting::Edge seen, float beyond, float variance, float usual) {
        if (seen == Sighting::CLEAR) ++clear;
        else if (beyond <= 0) return;
        ++used;
        sum += beyond * beyond / variance + std::log(variance / usual);
    };
    add(s.left_edge, e.left - s.left, across, side);
    add(s.right_edge, s.right - e.right, across, side);
    add(s.top_edge, e.top - s.top, high, up);
    add(s.bottom_edge, s.bottom - e.bottom, high, up);
    return clear == 0 ? kInf : sum * 4.0f / static_cast<float>(used);
}

bool RoadUser::possible() const {
    const double away = x(), hill = std::min(away / (2 * kTightHill), kOverhead / away);
    if (std::fabs(z_[GROUND]) > 2.0 * std::sqrt(groundVariance()) + hill) return false;
    return std::fabs(z_[HEIGHT] - std::log(kind(cls_).height)) < 4 * kind(cls_).height_spread;
}

bool RoadUser::cuesAgree() const {
    const Kind& k = kind(cls_);
    if (std::fabs(z_[GROUND]) > 2.0 * std::sqrt(groundVariance())) return false;
    if (std::fabs(z_[HEIGHT] - std::log(k.height)) > 2.5 * k.height_spread) return false;
    return turned_ || !vehicle(cls_) || std::fabs(z_[WIDTH] - std::log(k.width)) < 2.5 * k.width_spread;
}

float RoadUser::x() const { return static_cast<float>(std::exp(z_[DIST])); }
float RoadUser::vy(float yaw_rate) const { return x() * (drift_ - yaw_rate); }
float RoadUser::width() const { return static_cast<float>(std::exp(z_[WIDTH])); }
float RoadUser::height() const { return static_cast<float>(std::exp(z_[HEIGHT])); }
float RoadUser::length() const { return turned_ ? kind(cls_).width : kind(cls_).length; }
float RoadUser::sigmaX() const { return x() * static_cast<float>(std::sqrt(std::max(0.0, p_[DIST][DIST]))); }

float RoadUser::sigmaVx() const {
    const double r = z_[RATE];
    return x() * static_cast<float>(std::sqrt(std::max(0.0, p_[RATE][RATE] + r * r * p_[DIST][DIST] + 2 * r * p_[DIST][RATE])));
}

float RoadUser::sigmaRate() const { return static_cast<float>(std::sqrt(std::max(0.0, p_[RATE][RATE]))); }

float RoadUser::sigmaY() const { return x() * std::sqrt(std::max(0.0f, pbb_)); }

float RoadUser::sigmaVy() const { return x() * std::sqrt(std::max(0.0f, pdd_)); }

} // namespace miles
