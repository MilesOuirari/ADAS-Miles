#include "heading.hpp"
#include <algorithm>
#include <cmath>
#include <tuple>

namespace miles {
namespace {

constexpr float kPi         = 3.14159265f;
constexpr float kMoveMemory = 0.8f;        ///< The tracker keeps correcting its speeds: older ones count that long [s]
constexpr float kDoubtMemory = 0.2f, kAgainst = 0.7f;            ///< But this long if they speak against the answer [s], [logarithm of the odds]
constexpr float kAheadDoubt = 1.3f, kSideDoubt = 4.0f;            ///< The tracker is too sure of its speeds: real error / the one it states
constexpr float kPersonDoubt = 1.3f, kPersonTrust = 2.2f;         ///< People are narrow and close: their boxes hardly wander sideways, so each look counts more
constexpr float kLookMemory = 0.4f;        ///< And so are directions of the network
constexpr float kLeastNet   = 0.10f;       ///< The network is never better than this [rad]
constexpr float kSlip       = 0.07f;       ///< Nor does a car move exactly where it points [rad]
constexpr float kReversed   = 0.05f;       ///< Share of looks that take front for rear
constexpr float kStuck      = 0.05f;       ///< Share of vehicles it takes for turned round in every look: repeating it makes nothing surer
constexpr float kBinWidth   = 0.25f;       ///< How exactly the shares of the network tell a direction [rad]
constexpr float kWrong      = 0.02f;       ///< Share that says nothing at all
constexpr float kGrowthMemory = 0.6f;      ///< [s]
constexpr float kStands     = 0.5f;        ///< Before its movement is known
constexpr float kBackwards  = 0.02f;       ///< Share of moving vehicles that reverse,
constexpr float kSlowly     = 2.5f;        ///< at about this speed [m/s]
constexpr float kWindow     = 0.75f;       ///< Directions this close belong to one answer [rad]
constexpr float kSure       = 0.75f, kUnsure = 0.5f;              ///< Share for an answer how it stands, and for keeping it
constexpr float kFront      = 0.85f, kDarkFront = 0.97f;          ///< Share for an answer which end is the front. At night wrong speeds are the only witness
constexpr float kForget     = 0.03f;       ///< Per second towards "any direction"

float wrap(float a) { return std::remainder(a, 2 * kPi); }

/// Usual sizes: length, width, height [m].
std::array<float, 3> usual(ObjClass c) {
    switch (c) {
        case ObjClass::TRUCK:      return {8.0f, 2.5f, 3.2f};
        case ObjClass::BUS:        return {11.5f, 2.55f, 3.1f};
        case ObjClass::MOTORCYCLE: return {2.1f, 0.8f, 1.5f};
        case ObjClass::BICYCLE:    return {1.8f, 0.6f, 1.7f};
        case ObjClass::PERSON:     return {0.5f, 0.6f, 1.72f};
        default:                   return {4.4f, 1.83f, 1.5f};
    }
}

} // namespace

/// Bayes with a likelihood given as logarithms; `weight` below 1 for looks that repeat each other.
void Heading::multiply(Share& log_likelihood, float weight) {
    const float top = *std::max_element(log_likelihood.begin(), log_likelihood.end());
    if (!std::isfinite(top)) return;
    float sum = 0;
    for (size_t i = 0; i < p_.size(); ++i) sum += p_[i] *= std::exp(weight * (log_likelihood[i] - top));
    if (!(sum > 1e-20f)) { p_.fill(1.0f / kBins); return; }
    for (float& v : p_) v /= sum;
}

/// How quickly something grows, from the line through its last values.
void Heading::Growth::add(float dt, float value) {
    // The newest value is at time 0; all others move into the past.
    square_ += dt * (dt * count_ - 2 * time_);
    product_ -= dt * sum_;
    time_ -= dt * count_;
    const float keep = std::exp(-dt / kGrowthMemory);
    for (float* v : {&count_, &sum_, &time_, &square_, &product_}) *v *= keep;
    count_ += 1;
    sum_ += value;
}

float Heading::Growth::rate() const {
    const float spread = count_ * square_ - time_ * time_;
    return spread > 1e-4f ? (count_ * product_ - time_ * sum_) / spread : 0;
}

/// How well each direction explains the speed over the ground, whatever its amount.
void Heading::moved(const RoadUser& user, const Conditions& around, float dt) {
    if (!around.speed_known) return;
    const float ahead = around.speed + user.vx() - around.yaw_rate * user.y(), right = user.vy(0);
    const float slip = kSlip * std::hypot(ahead, right);
    // The tracker weighs growth against the place on the road. Where they do not agree nobody knows how it moves.
    const float apart = user.x() * growth_.rate();
    const float sx = std::hypot(std::hypot(apart, slip), kAheadDoubt * user.sigmaVx() + 0.2f + 0.01f * user.x());
    const float sy = std::hypot((person_ ? kPersonDoubt : kSideDoubt) * user.sigmaVy() + 0.15f, slip);
    if (!std::isfinite(ahead + right + sx + sy)) return;
    const float fastest = person_ ? 3.0f : 30.0f, c = ahead * ahead / (sx * sx) + right * right / (sy * sy);
    // Along one direction every speed is possible: the integral over all of them.
    const auto moves = [&](float cu, float cv) {
        const float a = cu * cu / (sx * sx) + cv * cv / (sy * sy), b = cu * ahead / (sx * sx) + cv * right / (sy * sy);
        return std::sqrt(kPi / (2 * a)) * std::exp(-0.5f * std::max(0.0f, c - b * b / a)) * std::erfc(-b / std::sqrt(2 * a)) / fastest;
    };
    const float reverse = kBackwards * std::exp(-0.5f * (ahead * ahead + right * right) / (kSlowly * kSlowly));
    Share l;
    for (size_t i = 0; i < l.size(); ++i) {
        const float h = (static_cast<float>(i) + 0.5f) * 2 * kPi / kBins - own_, cu = std::cos(h), cv = std::sin(h);
        l[i] = std::log(kStands * std::exp(-0.5f * c) + (1 - kStands) * ((1 - reverse) * moves(cu, cv) + reverse * moves(-cu, -cv)) + 1e-9f);
    }
    // Who stands says nothing about directions, and what was known from before stays.
    const auto ends = std::minmax_element(l.begin(), l.end());
    const auto best = [&l](float at) {
        float most = -kInf;
        for (size_t i = 0; i < l.size(); ++i) if (std::fabs(wrap((static_cast<float>(i) + 0.5f) * 2 * kPi / kBins - at)) < kWindow) most = std::max(most, l[i]);
        return most;
    };
    // An answer is given slowly and taken back quickly.
    const bool against = known_ && best(held_ + kPi) > best(held_) + kAgainst;
    const float top = *ends.second, news = std::min(1.0f, dt / (against ? kDoubtMemory : kMoveMemory)) * (1 - std::exp(*ends.first - top));
    for (size_t i = 0; i < l.size(); ++i) way_[i] += news * ((person_ ? kPersonTrust : 1) * (l[i] - top) - way_[i]);
}

/// What the network said about the direction it faces. If it gives a share for every direction, these are its
/// doubts between front and rear; else a usual share of confusions is assumed.
void Heading::faced(const Detection& d, float bearing) {
    if (!std::isfinite(d.heading) || !(d.heading_sigma > 0 && d.heading_sigma < 2)) return;
    constexpr size_t n = std::tuple_size<decltype(d.facing)>::value;
    const auto bell = [](float off, float s) { return std::exp(-0.5f * off * off / (s * s)) / (s * 2.5066f); };
    const float s = std::max(kLeastNet, d.heading_sigma), at = d.heading + bearing + own_;
    float sum = 0;
    for (const float v : d.facing) sum += v;
    const bool shares = std::isfinite(sum) && sum > 0.5f && *std::min_element(d.facing.begin(), d.facing.end()) >= 0;
    std::array<float, n> other{};                                 // shares of all other directions
    float main = 1 - kReversed, back = kReversed;
    if (shares) {
        main = back = 0;
        for (size_t k = 0; k < n; ++k) {
            const float share = d.facing[k] / sum, off = std::fabs(wrap(static_cast<float>(k) * 2 * kPi / n - d.heading));
            if (off < kWindow) main += share; else if (kPi - off < kWindow) back += share; else other[k] = share;
        }
    }
    Share l;
    for (size_t i = 0; i < l.size(); ++i) {
        const float off = wrap((static_cast<float>(i) + 0.5f) * 2 * kPi / kBins - at);
        float density = main * bell(off, s) + back * bell(kPi - std::fabs(off), s);
        for (size_t k = 0; k < n; ++k) if (other[k] > 0.005f) density += other[k] * bell(wrap(off + d.heading - static_cast<float>(k) * 2 * kPi / n), kBinWidth);
        l[i] = std::log((1 - kWrong) * density + kWrong / (2 * kPi));
    }
    multiply(l, std::min(1.0f, since_look_ / kLookMemory));
    const Share told = p_;
    float all = 0;
    for (size_t i = 0; i < p_.size(); ++i) all += p_[i] = std::max(told[i], kStuck * told[(i + kBins / 2) % kBins]);
    for (float& v : p_) v /= all;
    since_look_ = 0;
}

/// The strongest direction, unless the one that was given out is still good. Front and rear are one question, how the
/// road user stands is another: often only the second one has an answer.
void Heading::judge() {
    Share p = p_;
    float all = 0;
    const float level = *std::max_element(way_.begin(), way_.end());
    for (size_t i = 0; i < p.size(); ++i) all += p[i] *= std::exp(way_[i] - level);
    for (float& v : p) v /= all;
    /// Everything close to one direction or to the opposite one.
    struct Lying { float at = 0, share = 0, front = 0, spread = 0; };
    const auto around = [&p](float at) {
        float front = 0, sum = 0, first = 0, second = 0;
        for (size_t i = 0; i < p.size(); ++i) {
            float off = wrap((static_cast<float>(i) + 0.5f) * 2 * kPi / kBins - at);
            if (std::fabs(off) < kWindow) front += p[i];
            if (std::fabs(off) > kPi / 2) off = wrap(off + kPi);
            if (std::fabs(off) > kWindow) continue;
            sum += p[i];
            first += p[i] * off;
            second += p[i] * off * off;
        }
        const float m = first / std::max(1e-6f, sum);
        return Lying{wrap(at + m), sum, front, std::sqrt(std::max(0.0f, second / std::max(1e-6f, sum) - m * m))};
    };
    const float sure = dark_ ? kDarkFront : kFront;
    const auto top = std::max_element(p.begin(), p.end());
    Lying best = around((static_cast<float>(top - p.begin()) + 0.5f) * 2 * kPi / kBins);
    best = around(best.at);                                       // once more around the middle of it
    if (known_) {
        const Lying kept = around(held_);
        const float turn = std::fabs(wrap(best.at - kept.at));
        // Another direction takes over only when it is clear by itself.
        const bool same = std::min(turn, kPi - turn) < kWindow, reversed = same && turn > kPi / 2 && best.front >= sure;
        if (!reversed && (same || best.share < kSure)) best = kept;
    }
    known_ = best.share >= (known_ ? kUnsure : kSure);
    held_ = best.at;
    front_ = known_ && best.front >= (front_ ? kUnsure : sure);
    sigma_ = front_ ? std::hypot(best.spread, 0.6f * (1 - best.front)) : kPi / 2;
}

void Heading::update(float dt, float turned, const RoadUser& user, const Conditions& around, const Sighting* seen) {
    own_ = wrap(own_ + turned);
    since_look_ += dt;
    person_ = user.cls() == ObjClass::PERSON;
    // Directions change: people quickly, vehicles only as fast as they can turn.
    const float turn = person_ ? 0.7f : 0.25f, bin = 2 * kPi / kBins;
    const float share = std::min(0.3f, 0.5f * turn * turn * dt / (bin * bin)), any = std::min(1.0f, kForget * dt) / kBins;
    const Share old = p_;
    for (size_t i = 0; i < p_.size(); ++i)
        p_[i] = (1 - any * kBins) * ((1 - 2 * share) * old[i] + share * (old[(i + 1) % kBins] + old[(i + kBins - 1) % kBins])) + any;
    for (float& v : way_) v *= std::max(0.0f, 1 - (person_ ? 10 : 1) * kForget * dt);
    since_height_ += dt;
    tracked_ += dt * user.vx() / std::max(1.0f, user.x());
    if (seen) {
        const Detection& d = seen->detection;
        dark_ = d.dark;
        if (seen->heightSeen() && d.box.height() > 1) {
            growth_.add(since_height_, std::log(d.box.height()) + tracked_);
            since_height_ = 0;
        }
        moved(user, around, dt);
        if (seen->widthSeen()) faced(d, std::atan((seen->left + seen->right) / 2));
        if (seen->whole() && d.length > 0.2f && d.width > 0.2f && d.height > 0.4f && std::isfinite(d.length + d.width + d.height)) {
            sizes_ = std::min(20.0f, sizes_ + 1);
            const float now[3] = {d.length, d.width, d.height};
            for (int i = 0; i < 3; ++i) size_[i] += (now[i] - size_[i]) / sizes_;
        }
    }
    judge();
}

float Heading::angle() const { return known_ ? wrap(held_ - own_) : 0; }

Track::Body Heading::body(const RoadUser& user, float pose_height, float pitch_sigma) const {
    Track::Body out;
    // Without a direction only what is seen from the front or from behind has a known shape.
    if (!known_ && user.turned()) return out;
    const std::array<float, 3> typical = usual(user.cls());
    float size[3];
    for (size_t i = 0; i < 3; ++i) size[i] = sizes_ > 0 ? std::clamp(size_[i], 0.5f * typical[i], 1.8f * typical[i]) : typical[i];
    const Sighting e = user.expected();
    const float h = known_ ? angle() : 0, c = std::fabs(std::cos(h)), s = std::fabs(std::sin(h));
    const float middle = (e.left + e.right) / 2, wide = e.right - e.left;
    if (!(user.x() > 0.5f && wide > 1e-4f)) return out;
    // For every size there is one place where the corners reach from the left to the right side of the box.
    // The best one has a likely size, stands where the box ends below, and is not far from the track.
    const float size_sigma = sizes_ > 2 ? 0.07f : 0.13f, track_sigma = user.sigmaX() + 0.03f * user.x() + (s > 0.4f ? 0.12f * user.x() : 0);
    float least = kInf, scale = 1, near = user.x(), x = near, y = 0;
    // Where the picture ends is not the side of the vehicle: then only the other side is matched, with the
    // distance of the track and the usual size.
    const int cut = user.cutSide();
    for (float k = cut ? 1 : 0.72f; k < (cut ? 1.01f : 1.4f); k *= 1.04f) {
        const float half_l = 0.5f * k * size[0], half_w = 0.5f * k * size[1], reach = half_l * c + half_w * s;
        float n = near, px = 0, py = middle * n;
        for (int i = 0; i < 6; ++i) {
            px = n + reach;
            float lo = kInf, hi = -kInf;
            for (float a : {-half_l, half_l}) for (float b : {-half_w, half_w}) {
                const float right = (py + a * std::sin(h) + b * std::cos(h)) / std::max(0.5f, px + a * std::cos(h) - b * std::sin(h));
                lo = std::min(lo, right);
                hi = std::max(hi, right);
            }
            if (cut) { py += (cut > 0 ? e.left - lo : e.right - hi) * px; continue; }
            n = std::clamp(n * (hi - lo) / wide, 0.5f * user.x(), 2 * user.x());
            py += (middle - (lo + hi) / 2) * px;
        }
        const float by_size = std::log(k) / size_sigma, by_ground = (pose_height / n - e.bottom) / pitch_sigma, by_track = (n - user.x()) / track_sigma;
        const float cost = by_size * by_size + by_ground * by_ground + by_track * by_track;
        if (cost < least) { least = cost; scale = k; near = n; x = px; y = py; }
    }
    if (!std::isfinite(least)) return out;
    // Beside us a direction that is a little wrong would push a long vehicle into our lane: the track knows
    // the middle of its near end better, unless it stands across the road.
    if (s < 0.4f) {
        const float room = 0.4f + 0.04f * user.x(), length = scale * size[0], track_y = user.y() + 0.5f * length * std::sin(h);
        near = std::clamp(near, user.x() - 2 * room, user.x() + 2 * room);
        x = near + 0.5f * (length * c + scale * size[1] * s);
        if (!cut) y = std::clamp(y, track_y - room, track_y + room);
    }
    out.length = scale * size[0];
    out.width = scale * size[1];
    // The upper edge of the box is its nearest edge if it is higher than the lens, else its farthest.
    const float at = e.top < 0 ? near : near + out.length * c + out.width * s;
    out.height = std::clamp(pose_height - e.top * at, 0.7f * size[2], 1.4f * size[2]);
    out.ahead = x - user.x();
    out.right = y - user.y();
    return out;
}

} // namespace miles
