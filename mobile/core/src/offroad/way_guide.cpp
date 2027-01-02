#include "offroad/way_guide.hpp"

namespace miles::offroad {
namespace {

constexpr double kSearch = 50;                      ///< Around the last place [m]
constexpr double kBeside = 10, kBesideWay = 20, kBackOn = 5;    ///< [m]
constexpr double kBesideSigma = 2.5;
constexpr double kElsewhere = 0.4, kElsewhereWay = 5;          ///< Another part of the way is so much nearer: a short cut. Share, [m]
constexpr double kNear = 12, kFar = 30, kFarthest = 45, kAhead = 2.5;       ///< Distance of the place to steer for [m], [s]
constexpr double kClear = 3;                        ///< It is at least so many sigmas away
constexpr double kUnsure = kMostUnsure, kSureAgain = 0.38;      ///< Of the arrow [rad]
constexpr double kArrived = 15, kMostArrived = 50;  ///< [m]
constexpr double kKnowsDirection = 20 * kDegree;
constexpr double kFits = 5, kFitsTurn = 15 * kDegree;           ///< For being on the way [m], [rad]
/// [m], share, [m per 100 m]. Tried on a quarry with a real SLAM track: 0.2 and 3 left 2.1 m across in 90 %, these 1.6 m, more did not help.
constexpr double kPullEvery = 5, kPullPart = 0.3, kPullMost = 5;
constexpr double kTurnPart = 0.004, kTurnMost = 6 * kDegree;    ///< [rad per metre aside], [rad per 100 m]
constexpr double kHeldGps = 2, kHeld = 1, kHeldDrift = 0.02;    ///< Across, once it is held against the way [m], [m], share of the way since
constexpr double kShort = 20;                       ///< [m]
constexpr double kTurningLoop = 100, kTurningWide = 45;         ///< A half circle of 20 m radius is 63 m long and 40 m wide [m]
constexpr double kTurningEnd = 20;                  ///< Together so much way straight on before and after it [m]
constexpr double kTurningFits = 60 * kDegree, kTurningOff = 100 * kDegree;

} // namespace

int32_t withoutTurning(const std::vector<Mark>& marks, int32_t end, const Here& car) {
    const auto at = [&](int32_t i) -> const WayPoint& { return marks[static_cast<size_t>(i)].p; };
    // Direction home at a point, over some metres because single legs are rough.
    const auto home = [&](int32_t i) {
        double x = at(i).x, y = at(i).y;
        for (int32_t j = marks[static_cast<size_t>(i)].before; j >= 0; j = marks[static_cast<size_t>(j)].before) {
            x = at(j).x; y = at(j).y;
            if (std::hypot(x - at(i).x, y - at(i).y) > 5) break;
        }
        return std::atan2(y - at(i).y, x - at(i).x);
    };
    if (end < 0 || static_cast<size_t>(end) >= marks.size() || !car.known) return end;
    // Most cars stand now, and the gyroscope has carried the direction; if nobody knows it, the last metres were driven forwards.
    const double nose = car.heading_sigma < 2 * kMostUnsure ? car.heading : wrap(home(end) + kPi);
    if (std::fabs(wrap(home(end) - nose)) < kTurningOff) return end;
    double along = std::hypot(car.x - at(end).x, car.y - at(end).y), nearest = kTurningWide;
    int32_t best = end;
    for (int32_t i = end; i >= 0 && along < kTurningLoop; i = marks[static_cast<size_t>(i)].before) {
        const double away = std::hypot(car.x - at(i).x, car.y - at(i).y);
        // So much longer than straight across that it was a turn, and not more than a turn.
        if (away < nearest && along > 12 && along > 1.3 * away && along < 0.5 * kPi * away + kTurningEnd && std::fabs(wrap(home(i) - nose)) < kTurningFits) { nearest = away; best = i; }
        const int32_t b = marks[static_cast<size_t>(i)].before;
        if (b < 0 || b >= i || at(i).gap) break;
        along += std::hypot(at(i).x - at(b).x, at(i).y - at(b).y);
    }
    return best;
}

void Guide::begin(const std::vector<Mark>& marks, int32_t end, const Return& back) {
    *this = Guide();
    route_.build(marks, end, back);
    running_ = true;
}

Here Guide::held(const Here& raw) const {
    Here h = raw;
    pull_.apply(raw.x, raw.y, h.x, h.y);
    h.heading = wrap(raw.heading + pull_.turn);
    return h;
}

Here Guide::drawn(const Here& raw) const {
    Here h = held(raw);
    if (!found_ || route_.empty()) return h;
    h.x -= static_cast<double>(route_.nodes()[spot_.leg].bent_x);
    h.y -= static_cast<double>(route_.nodes()[spot_.leg].bent_y);
    return h;
}

double Guide::sigmaAt(const Here& h, const Route::Node& n) const {
    const double gps = std::hypot(h.gps, static_cast<double>(n.fix));
    if (h.alone || n.alone) return gps;
    const double odometry = 0.3 + 0.01 * std::max(0.0, h.driven - static_cast<double>(n.driven));
    return std::min(gps, static_cast<double>(n.driven) < h.lost_at ? std::hypot(odometry, h.lost) : odometry);
}

Route::Spot Guide::find(const Here& h, double driven) const {
    const double moved = std::max(0.0, h.driven - driven), to = spot_.back - h.heading;
    return route_.nearest(h.x, h.y, spot_.along - kSearch - moved, spot_.along + kSearch + moved, spot_.along - moved * std::cos(to), h.heading_sigma < kKnowsDirection ? h.heading : NAN);
}

void Guide::follow(const Here& raw, const Return& back) {
    if (!running_ || route_.empty() || !raw.known) return;
    const double moved = std::max(0.0, raw.driven - driven_);
    if (found_ && estimated_ && !raw.estimated) { pull_ = {}; match_ = 0; }     // what was corrected without GPS, GPS knows better
    if (found_ && back.known) { route_.bend(back, spot_.along); x_ = raw.x; y_ = raw.y; }
    // GPS came back after a long time or changed its mind: the car may be anywhere on the way.
    const bool jumped = found_ && std::hypot(raw.x - x_, raw.y - y_) > moved + kSearch / 2;
    x_ = raw.x; y_ = raw.y;
    estimated_ = raw.estimated;
    const Here h = held(raw);
    if (!found_) {
        spot_ = route_.nearest(h.x, h.y, route_.length() - 2 * kSearch, route_.length(), route_.length());
        found_ = true;
        if (spot_.away > kBeside) { beside_ = true; spot_ = route_.nearest(h.x, h.y); }
    } else if (jumped) {
        spot_ = route_.nearest(h.x, h.y);
        match_ = aside_way_ = 0;
        beside_ = spot_.away > std::max(kBeside, kBesideSigma * std::min(sigmaAt(h, route_.nodes()[spot_.leg]), 15.0));
    } else if (beside_) {
        spot_ = route_.nearest(h.x, h.y);
    } else {
        spot_ = find(h, driven_);
    }
    const double sigma = sigmaAt(h, route_.nodes()[spot_.leg]), far = std::max(kBeside, kBesideSigma * std::min(sigma, 15.0));
    if (beside_) {
        if (spot_.away < std::max(kBackOn, 0.6 * far)) { beside_ = false; aside_way_ = 0; }
    } else {
        aside_way_ = spot_.away > far && !spot_.in_gap ? aside_way_ + moved : 0;
        const bool elsewhere = aside_way_ > kElsewhereWay && route_.nearest(h.x, h.y).away < kElsewhere * spot_.away;
        if (aside_way_ > kBesideWay || elsewhere || spot_.away > 4 * far) { beside_ = true; spot_ = route_.nearest(h.x, h.y); }
    }
    driven_ = h.driven;
    hold(h, spot_, moved);

    const WayGuide g = guide(raw);
    unsure_ = !(static_cast<double>(g.arrow_sigma) < (unsure_ ? kSureAgain : kUnsure));
    const Route::Node& start = route_.nodes().front();
    const double from = std::hypot(h.x - start.x, h.y - start.y), near = std::clamp(sigmaAt(h, start) / kOneAxis, kArrived, kMostArrived);
    arrived_ = from < (arrived_ ? near + 10 : near) || (spot_.along < std::max(3.0, std::min(sigma, kArrived)) && from < 2 * near);        // or the way has come to its end
}

void Guide::hold(const Here& h, const Route::Spot& s, double moved) {
    if (beside_ || s.in_gap || (h.alone && h.estimated)) { match_ = 0; steps_.clear(); return; }
    if (steps_.empty() || h.driven > steps_.back().driven + 1) steps_.push_back({h.driven, h.x, h.y, s.along});
    while (steps_.size() > 2 && h.driven - steps_[1].driven > 8) steps_.pop_front();
    const Step& then = steps_.front();
    if (h.driven - then.driven < 6) return;
    // Both as chords over the same metres: the direction of the phone and single legs are too rough for 15 degrees.
    const Route::Spot a = route_.at(then.along), b = route_.at(s.along);
    const double dx = h.x - then.x, dy = h.y - then.y, lx = b.x - a.x, ly = b.y - a.y;
    const double sigma = std::min(sigmaAt(h, route_.nodes()[s.leg]), 8.0);
    const bool fits = s.away < std::max(kFits, 1.2 * sigma) && s.along < then.along && std::hypot(dx, dy) > 3 && std::hypot(lx, ly) > 2 &&
                      std::fabs(wrap(std::atan2(dy, dx) - std::atan2(ly, lx))) < kFitsTurn + 0.5 * std::min(h.heading_sigma, kFitsTurn);
    if (fits) { match_ += moved; matched_at_ = h.driven; }
    else if (h.driven - matched_at_ > 10) match_ = 0;            // a short swerve is no other way
    if (!fits || match_ < kMatch || h.driven < next_pull_) return;
    next_pull_ = h.driven + kPullEvery;
    while (!pulled_.empty() && h.driven - pulled_.front().driven > 100) pulled_.pop_front();
    double shifted = 0, turned = 0;
    for (const Pulled& p : pulled_) { shifted += std::fabs(p.shift); turned += std::fabs(p.turn); }
    const double shift = std::clamp(kPullPart * s.aside, shifted - kPullMost, kPullMost - shifted);
    // Without GPS the direction drifts too; it shows as a distance that comes again and again. The way lies to the right: we have
    // to be turned to the right.
    const double turn = h.alone || (h.gps < 8 && !h.estimated) ? 0 : std::clamp(kTurnPart * s.aside, turned - kTurnMost, kTurnMost - turned);
    pulled_.push_back({h.driven, shift, turn});
    // About the place of the car, then across the way.
    Flat about;
    about.turn = turn;
    about.x = h.x - (std::cos(turn) * h.x - std::sin(turn) * h.y) - std::sin(s.back) * shift;
    about.y = h.y - (std::sin(turn) * h.x + std::cos(turn) * h.y) + std::cos(s.back) * shift;
    pull_ = about.after(pull_);
}

void Guide::aim(const Here& h, const Route::Spot& s, WayGuide& g) const {
    const double sigma = sigmaAt(h, route_.nodes()[s.leg]);
    const double across = matched(h) && !(h.alone && h.estimated) ? std::min(sigma, h.alone || h.gps < 8 ? kHeldGps : kHeld + kHeldDrift * (h.driven - matched_at_)) : sigma;
    const double ahead = std::max(std::clamp(kAhead * std::fabs(h.speed), kNear, kFar), std::min(kFarthest, kClear * across));
    const bool   away = beside_ || s.away > kBeside;
    // The first place on the way back that is so far from the car. Counted along the way it could lie beside the door.
    double to = s.along;
    for (double d = 0; s.away < ahead && to > 0 && d < 3 * ahead; d += 1) {
        const Route::Spot p = route_.at(to);
        if (std::hypot(p.x - h.x, p.y - h.y) >= ahead) break;
        to -= 1;
    }
    to = std::max(0.0, route_.overGap(s.along, to));
    const auto bearing = [&](double along, double& far) {
        const Route::Spot p = route_.at(along);
        far = std::hypot(p.x - h.x, p.y - h.y);
        return std::atan2(p.y - h.y, p.x - h.x);
    };
    double far, other;
    const double b = bearing(to, far), slip = std::min(sigma, 0.5 * ahead);
    // Where along the way the car is, is not known exactly either: that matters before a bend.
    const double bends = away ? 0 : 0.5 * std::fabs(wrap(bearing(to + slip, other) - bearing(std::max(0.0, to - slip), other)));
    g.arrow = static_cast<float>(wrap(b - h.heading));
    g.arrow_sigma = static_cast<float>(std::hypot(h.heading_sigma, std::atan(across / std::max(far, 1.0)), 0.7 * bends));
    g.sigma = static_cast<float>(sigma);
}

bool Guide::tooShort() const { return route_.length() < kShort; }

WayGuide Guide::guide(const Here& raw) const {
    WayGuide g;
    g.estimated = raw.estimated;
    g.left = static_cast<float>(route_.length());
    if (tooShort()) { g.state = WayState::EMPTY; return g; }
    g.state = WayState::UNSURE;
    if (!raw.known || !found_) return g;
    const Here h = held(raw);
    const Route::Spot s = beside_ ? spot_ : find(h, driven_);
    aim(h, s, g);
    g.left = static_cast<float>(s.along + (beside_ ? s.away : 0));
    g.aside = static_cast<float>(s.aside);
    double turn = 0, in = 0;
    if (!beside_ && route_.bend(s.along, turn, in)) { g.bend = static_cast<float>(turn); g.bend_in = static_cast<float>(in); }
    if (arrived_) {                                 // a ring ends where it began: then the whole way does not count any more
        const Route::Node& start = route_.nodes().front();
        g.left = std::min(g.left, static_cast<float>(std::hypot(h.x - start.x, h.y - start.y)));
        g.state = WayState::ARRIVED;
    }
    else if (unsure_ || !(g.arrow_sigma < static_cast<float>(kUnsure))) g.state = WayState::UNSURE;
    else g.state = beside_ ? WayState::BESIDE : WayState::ON_WAY;
    return g;
}

int32_t Guide::markHere() const {
    return running_ && found_ && !beside_ && !route_.empty() ? route_.markAt(spot_.along) : -1;
}

} // namespace miles::offroad
