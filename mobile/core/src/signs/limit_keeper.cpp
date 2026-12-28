#include "limit_keeper.hpp"
#include <algorithm>
#include <cmath>

namespace miles {
namespace {

constexpr double kForgotten = 5000;         // [m] without a new sign
constexpr float  kTurn = 1.047f;            // 60 degrees ...
constexpr double kTurnLength = 100;         // [m] ... within this way: a junction or a ramp, not a long bend
constexpr float  kWideTurn = 1.4f;          // 80 degrees ...
constexpr double kWideLength = 400;         // [m] ... within this way: a wide ramp, or a bend of a country road
constexpr float  kFasterAgain = 1.3f;       // times the limit ...
constexpr float  kOpenRoad = 75 / 3.6f;     // [m/s] ... and this fast behind the bend: we have left the ramp
constexpr float  kUnlikely = 2.0f;          // times the limit: nobody drives that ...
constexpr double kUnlikelyLength = 300;     // [m] ... for so long, we have missed the end of the limit
constexpr float  kUnlikelyInTown = 1.7f;    // times 50: behind a town everybody drives that
constexpr float  kMotorway = 110 / 3.6f;    // [m/s] nobody passes a town sign so fast
constexpr double kSamePlace = 15;           // [m] signs on both sides of the road or above each other
constexpr double kOneTown = 40;             // [m] two equal town signs so close are one, seen twice

constexpr float kOverhead = 4.2f;           // [m] on a gantry above the lanes
constexpr float kOwnLane = 2.4f;            // [m] beside the camera
constexpr float kLowest = 1.3f;             // [m] stickers on lorries hang lower
constexpr float kFree = 1.2f;               // [m] nothing stands this close to our path
constexpr float kRight = 10.0f, kLeft = 8.5f;
constexpr float kEndLeft = 16.0f;           // [m] the end of a town may stand only on the left, behind lanes and a cycle path
constexpr float kBoardLowest = 1.0f, kBoardHighest = 5.0f;   // [m] town signs may stand on short legs, never above the lanes
constexpr float kLowestOnPost = 0.6f;       // [m] a limit below a town sign is no sticker ...
constexpr float kOnePost = 1.2f;            // [m] ... if it is this near to the pole ...
constexpr double kOnePostAhead = 6;         // [m] ... and as far away
constexpr float kNearPost = 3.0f;           // [m] with few pictures places are less exact than that
constexpr double kNearPostAhead = 10;       // [m]
constexpr float kExitLane = 5.5f;           // [m] a sign this far right may stand beside an exit lane ...
constexpr float kFarTooFast = 2.4f;         // ... and does if we pass it so many times faster than it allows
constexpr float kFastRoad = 22;             // [m/s] nobody is asked to go ...
constexpr float kNotForUs = 4.0f;           // ... so many times slower from here: a yard, a letter that looks like a 5
constexpr float kOneRoad = 3.0f;            // [m] two equal signs this far apart stand on both sides of one road

bool overhead(const PassedSign& s) { return s.height > kOverhead; }

} // namespace

void LimitKeeper::reset() {
    limit_ = {};
    town_ = 0;
    waiting_.clear();
    way_.clear();
}

bool LimitKeeper::turned(float angle, double begin) const {
    if (way_.empty()) return false;
    const float now = way_.back().heading;
    return std::any_of(way_.begin(), way_.end(), [&](const Bend& b) { return b.driven >= begin && std::fabs(now - b.heading) > angle; });
}

SpeedLimit LimitKeeper::update(const Spot& car, const std::vector<PassedSign>& passed) {
    if (way_.empty() || car.driven - way_.back().driven > 1) way_.push_back({car.driven, car.heading});
    while (car.driven - way_.front().driven > kWideLength) way_.pop_front();
    if (turned(kTurn, car.driven - kTurnLength)) {
        limit_ = {};
        town_ = 0;
        waiting_.clear();
        way_.clear();
    }
    waiting_.insert(waiting_.end(), passed.begin(), passed.end());
    // A board that was hardly readable waits for others, but nobody waits because of it.
    const auto first = std::find_if(waiting_.begin(), waiting_.end(), [](const PassedSign& s) { return !s.town || s.sure; });
    if (first != waiting_.end() && car.driven - first->driven > kSamePlace) settle(car);
    waiting_.erase(std::remove_if(waiting_.begin(), waiting_.end(), [&](const PassedSign& s) {
        return s.town && !s.sure && car.driven - s.driven > 2 * kSamePlace;
    }), waiting_.end());
    if (limit_.source != SignSource::NONE) {
        limit_.distance = static_cast<float>(car.driven - since_);
        const float share = limit_.kmh > 0 ? 3.6f * car.speed / static_cast<float>(limit_.kmh) : 0;
        behind_bend_ = behind_bend_ || turned(kWideTurn, since_);
        if (share < (of_town_ ? kUnlikelyInTown : kUnlikely)) likely_ = car.driven;
        const bool ramp_ended = behind_bend_ && share > kFasterAgain && car.speed > kOpenRoad;
        if (limit_.distance > kForgotten || ramp_ended || car.driven - likely_ > kUnlikelyLength) limit_ = {};
    }
    return limit_;
}

void LimitKeeper::settle(const Spot& car) {
    std::vector<PassedSign> all, towns;
    for (const PassedSign& s : waiting_) (s.town ? towns : all).push_back(s);
    waiting_.clear();
    const PassedSign* town = readTownSign(car, towns);
    const auto below_town = [&](const PassedSign& s, float side, double ahead) {
        return std::any_of(towns.begin(), towns.end(), [&](const PassedSign& t) {
            return t.sure && t.height > s.height && std::fabs(t.right - s.right) < side && std::fabs(t.driven - s.driven) < ahead;
        });
    };
    std::vector<PassedSign> ours;
    for (const PassedSign& s : all) {
        if (!s.sure || (s.plate_sure && s.plate == PLATE_OTHERS)) continue;     // even two different ones say nothing about our limit
        if (overhead(s)) {
            if (std::fabs(s.right) <= kOwnLane) ours.push_back(s);
            continue;
        }
        if (s.height < (below_town(s, kOnePost, kOnePostAhead) ? kLowestOnPost : kLowest) || std::fabs(s.right) < kFree || s.right > kRight || s.right < -kLeft) continue;
        const float share = s.kmh > 0 ? 3.6f * car.speed / static_cast<float>(s.kmh) : 0;
        if (share > kFarTooFast && s.right > kExitLane) continue;
        if (share > kNotForUs && car.speed > kFastRoad) continue;
        // The same sign twice on one side of us: both belong to the road over there.
        const bool elsewhere = std::any_of(all.begin(), all.end(), [&](const PassedSign& o) {
            return !overhead(o) && o.height > kLowest && o.kmh == s.kmh && o.right * s.right > 0 && std::fabs(o.right - s.right) > kOneRoad;
        });
        if (!elsewhere) ours.push_back(s);
    }
    // Every lane has its own sign, but none was right above us: they count if all say the same.
    if (ours.empty()) {
        const PassedSign* near = nullptr;
        bool same = true;
        for (const PassedSign& s : all) {
            if (!s.sure || !overhead(s)) continue;
            if (near && near->kmh != s.kmh) same = false;
            if (!near || std::fabs(s.right) < std::fabs(near->right)) near = &s;
        }
        if (near && same && std::fabs(near->right) < 2 * kOwnLane) ours.push_back(*near);
    }

    // An end sign where a town begins ends what was before, not the limit of the town. And a higher limit that
    // stands clearly in front of the town ends there.
    if (town && town->kmh > 0) ours.erase(std::remove_if(ours.begin(), ours.end(), [&](const PassedSign& s) {
        return s.kmh < 0 || (s.kmh > town->kmh && s.driven < town->driven - kNearPostAhead);
    }), ours.end());

    // A limit without a condition counts most, then "when wet", then the nearest.
    const PassedSign* best = nullptr;
    const auto rank = [](const PassedSign& s) { return s.plate == PLATE_NONE ? 0 : s.plate == PLATE_WET ? 1 : 2; };
    for (const PassedSign& s : ours) {
        if (!s.plate_sure) continue;
        if (!best || rank(s) < rank(*best) || (rank(s) == rank(*best) && std::fabs(s.right) < std::fabs(best->right))) best = &s;
    }
    if (!best) {
        // Something else than 50 seems to hang below the town sign, but we could not read it or its place well.
        const bool guess = std::any_of(all.begin(), all.end(), [&](const PassedSign& s) {
            return s.kmh > 0 && s.kmh != 50 && (s.plate == PLATE_NONE || !s.plate_sure) &&
                   below_town(s, kNearPost, kNearPostAhead);
        });
        if (town && guess) limit_ = {};
        return;
    }
    const bool torn = std::any_of(ours.begin(), ours.end(), [&](const PassedSign& s) {
        return s.plate_sure && rank(s) == rank(*best) && s.kmh != best->kmh && std::fabs(s.right) < 1.7f * std::fabs(best->right);
    });
    if (torn) {                              // two answers, equally near: rather show nothing
        limit_ = {};
        return;
    }
    accept(*best);
}

/// Those who leave a town see, on the left, the back of the sign for those who arrive: for the end one side is
/// enough. The beginning stands on the right, a sign on the left only repeats it or belongs to another road.
/// A limit at the same place is looked at afterwards and counts more.
const PassedSign* LimitKeeper::readTownSign(const Spot& car, const std::vector<PassedSign>& towns) {
    if (car.speed > kMotorway) return nullptr;
    const bool arriving = std::any_of(towns.begin(), towns.end(), [](const PassedSign& s) { return s.kmh > 0 && s.right > 0; });
    const PassedSign* best = nullptr;
    for (const PassedSign& s : towns) {
        if (!s.sure || s.height < kBoardLowest || s.height > kBoardHighest) continue;
        if (std::fabs(s.right) < kFree || s.right > kRight || s.right < (s.kmh < 0 ? -kEndLeft : -kLeft)) continue;
        if (s.kmh > 0 && !arriving) continue;
        if (!best || s.kmh > best->kmh) best = &s;         // from one town into the next: it begins
    }
    if (!best) return nullptr;
    // Seen a second time it must not replace the limit behind it.
    if (best->kmh != town_ || std::fabs(best->driven - town_driven_) > kOneTown) {
        accept(*best);
        of_town_ = true;
    }
    town_ = best->kmh;
    town_driven_ = best->driven;
    return best;
}

void LimitKeeper::accept(const PassedSign& s) {
    if (s.plate == PLATE_OTHERS) return;
    const bool known = limit_.source != SignSource::NONE;
    const bool stricter = !known || limit_.kmh < 0 || s.kmh < limit_.kmh;
    if (s.plate == PLATE_TIME) {             // applies only at some hours: what we knew may be wrong now
        if (stricter) limit_ = {};
        return;
    }
    if (s.plate == PLATE_WET && !stricter) return;       // our limit is the lower one anyway
    limit_.kmh = s.kmh;
    limit_.confidence = s.confidence;
    limit_.wet_only = s.plate == PLATE_WET;
    limit_.source = SignSource::CAMERA;
    of_town_ = false;
    since_ = likely_ = s.driven;
    behind_bend_ = false;
}

} // namespace miles
