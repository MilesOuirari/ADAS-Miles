#include "miles/road.hpp"
#include "sight_look.hpp"
#include <algorithm>
#include <cmath>

namespace miles {
namespace {

using namespace sight;

constexpr float kDeg = 3.14159265f / 180;
constexpr Time  kNever = 1e12;

struct Limit { float reduced, blind; };

constexpr float kLeave = 1.3f;                  // A state ends only this far on the good side of its limit
constexpr float kSharp = 0.17f;                 // Clear pictures: 0.24 and more; fog of 150 m: 0.05
constexpr float kClear = 0.015f;                // Fog of 40 m: 0
constexpr Limit kCovered{0.15f, 0.60f};         // Clear pictures: 0.06 at most
constexpr Limit kCoveredSomewhere{0.30f, 0.60f};    // The same with unknown horizon, clear pictures: 0.16
constexpr Limit kShaking{0.8f * kDeg, 2.5f * kDeg};     // Rough roads: 0.5 degrees
constexpr float kEmpty = 0.95f;
constexpr float kBlack = 16, kDim = 50;         // Brightness 0..255

} // namespace

struct SightCheck::Impl {
    /// What the last second or two looked like.
    struct Seen {
        float sharp    = 0;                     // Share of cells at the horizon with a clear and sharp edge
        float clear    = 0;                     // Share with a clear edge, blurred or not, there and on the road before it
        float light    = 0;                     // Brightness at the horizon
        float burnt    = 0;                     // Share of samples at the upper end of the scale
        float empty    = 0;                     // Share of cells without any drawing in the whole picture
        float shaking  = 0;                     // Nodding between pictures beyond the steady movement [rad]
    };

    CameraPose pose;
    Looker looker;
    Look  look, before;
    Time  last = 0;
    bool  has_last = false;
    bool  has_before = false, has_shift = false;
    float last_shift = 0;
    Seen  seen;
    int   band = 4, rows = 3;                   // Rows of cells at the horizon, where the traffic is
    bool  band_known = false;

    std::array<float, kCells> empty_for{};      // Seconds of driving without any drawing in a cell
    float covered = 0;                          // Share of cells at the horizon that are empty for long
    float covered_light = 0, others = 0;        // Brightness there, and edges in the cells next to them

    std::array<Cell, kCells> past{};            // The picture about a second ago
    Time  past_time = -kNever;
    float frozen_for = 0;                       // Seconds of driving with the same picture

    Visibility           shown;
    std::array<float, 3> as_bad{}, better{};    // Seconds since it is at least that bad, or better than that
    float                other_reason_for = 0;  // Seconds for which the reason has differed from the one shown

    void       forget();
    void       findBand(const Image& image);
    void       smooth(const Image& image, float dt);
    void       watchCells(float dt, float speed);
    Visibility judge(bool driving) const;
    void       decide(const Visibility& now, float dt);
};

/// The past says nothing about the next picture; what is shown stays.
void SightCheck::Impl::forget() {
    has_before = has_shift = false;
    empty_for.fill(0);
    covered = frozen_for = 0;
    past_time = -kNever;
    as_bad.fill(0);
    better.fill(0);
}

void SightCheck::Impl::findBand(const Image& image) {
    const float y = pose.valid ? RoadView{image.cam, pose, 0}.horizon(image.cam.cx) / static_cast<float>(image.height()) : -1;
    band_known = y > 0 && y < 1;
    if (band_known) {
        rows = 3;                               // Two above; below it only the far part of the road
        band = std::clamp(static_cast<int>(std::lround(y * kRows)) - 2, 0, kRows - rows);
        return;
    }
    // Without a calibrated camera: where most can be seen, but not on the bonnet.
    rows = 4;
    int most = -1;
    for (int first = 1; first + rows <= 9; ++first) {
        int n = 0;
        for (int r = first; r < first + rows; ++r)
            for (int c = 1; c < kCols - 1; ++c) n += look.at(c, r).edges > 0.02f;
        if (n > most) { most = n; band = first; }
    }
}

void SightCheck::Impl::smooth(const Image& image, float dt) {
    Seen now;
    int  empty = 0;
    const float n = static_cast<float>(rows * (kCols - 2));
    for (int r = band; r < std::min(band + 4, kRows); ++r)
        for (int c = 1; c < kCols - 1; ++c) {
            const Cell& cell = look.at(c, r);
            now.clear += (cell.edges > 0.02f ? 1.0f : 0.0f) / (4 * (kCols - 2));
            if (r >= band + rows) continue;
            now.sharp += (cell.sharp > 0.02f ? 1.0f : 0.0f) / n;
            now.light += cell.mean / n;
        }
    for (const Cell& c : look.cells) {
        empty += c.faint < 0.01f;
        now.burnt += c.burnt / kCells;
    }
    now.empty = static_cast<float>(empty) / kCells;

    // Only up and down: driving never moves the whole picture that way. Slow
    // pictures tell nothing about vibration, and empty ones give random movement.
    if (has_before && dt < 0.25f && now.clear > 0.1f) {
        const float moved = shift(before, look);
        if (has_shift) now.shaking = std::fabs(moved - last_shift) / 2 * static_cast<float>(look.step) / std::max(1.0f, image.cam.fy);
        last_shift = moved;
        has_shift = true;
    } else {
        has_shift = false;
    }

    const auto follow = [&](float& v, float to, float time) { v += (has_before ? std::min(1.0f, dt / time) : 1.0f) * (to - v); };
    follow(seen.sharp, now.sharp, 1);
    follow(seen.clear, now.clear, 1);
    follow(seen.light, now.light, 1);
    follow(seen.burnt, now.burnt, 1);
    follow(seen.empty, now.empty, 0.5f);
    follow(seen.shaking, now.shaking, 1.5f);
}

/// A spot on the lens stays where it is while the road goes by.
void SightCheck::Impl::watchCells(float dt, float speed) {
    const bool driving = speed > 3;
    int   count = 0, other = 0;
    float light = 0, edges = 0;
    for (int i = 0; i < kCells; ++i) {
        const Cell& c = look.cells[static_cast<size_t>(i)];
        float& t = empty_for[static_cast<size_t>(i)];
        if (c.faint >= 0.01f) t = 0;
        else if (driving) t += dt;
    }
    const auto lasting = [&](int c, int r) { return empty_for[static_cast<size_t>(r * kCols + c)] > 4; };
    // The two rows at the horizon; if it is unknown, the two that see most.
    int first = band + 1, least = kCols * 2 + 1;
    if (!band_known)
        for (int r = band; r < band + rows - 1; ++r) {
            int n = 0;
            for (int c = 0; c < kCols; ++c) n += lasting(c, r) + lasting(c, r + 1);
            if (n < least) { least = n; first = r; }
        }
    for (int r = first; r < first + 2; ++r)
        for (int c = 0; c < kCols; ++c) {
            if (lasting(c, r)) { ++count; light += look.at(c, r).mean; }
            else { ++other; edges += look.at(c, r).edges; }
        }
    covered = static_cast<float>(count) / (2 * kCols);
    covered_light = count ? light / static_cast<float>(count) : 0;
    others = other ? edges / static_cast<float>(other) : 0;

    if (last - past_time < 1) return;
    int same = 0;
    for (int i = 0; i < kCells; ++i) {
        const Cell &a = look.cells[static_cast<size_t>(i)], &b = past[static_cast<size_t>(i)];
        same += std::fabs(a.mean - b.mean) < 1 + 0.02f * b.mean && std::fabs(a.edges - b.edges) < 0.03f;
    }
    // In fog every picture looks the same; that is judged elsewhere.
    if (same < kCells * 95 / 100 || seen.sharp < kSharp) frozen_for = 0;
    else if (speed > 5 && last - past_time < 2) frozen_for += static_cast<float>(last - past_time);
    past = look.cells;
    past_time = last;
}

Visibility SightCheck::Impl::judge(bool driving) const {
    const bool was_reduced = shown.sight != Sight::GOOD, was_blind = shown.sight == Sight::BLIND;
    const auto high = [&](float v, const Limit& l) {
        return v > l.blind / (was_blind ? kLeave : 1) ? Sight::BLIND : v > l.reduced / (was_reduced ? kLeave : 1) ? Sight::REDUCED : Sight::GOOD;
    };

    if (seen.empty > kEmpty / (was_blind ? 1.05f : 1)) {
        if (seen.burnt > 0.5f) return {Sight::BLIND, SightReason::GLARE};
        // On the darkest road the own headlights still show something, in the
        // thickest fog the road right ahead.
        if (seen.light < kBlack) return {Sight::BLIND, driving ? SightReason::COVERED : SightReason::DARK};
        return {Sight::BLIND, seen.light > 80 && seen.empty < 0.99f ? SightReason::LOW_CONTRAST : SightReason::COVERED};
    }
    if (frozen_for > 5) return {Sight::BLIND, SightReason::COVERED};

    Visibility worst;
    const auto consider = [&](const Visibility& v) { if (v.sight > worst.sight) worst = v; };
    consider({high(seen.shaking, kShaking), SightReason::SHAKING});
    const bool nothing = seen.clear < kClear * (was_blind ? kLeave : 1), little = seen.sharp < kSharp * (was_reduced ? kLeave : 1);
    const Visibility unclear{nothing ? Sight::BLIND : little ? Sight::REDUCED : Sight::GOOD,
                             seen.burnt > 0.02f ? SightReason::GLARE : seen.light < kDim ? SightReason::DARK : SightReason::LOW_CONTRAST};
    // Next to a spot the picture is clear, in fog it is not.
    Visibility spot{others > 0.03f ? high(covered, band_known ? kCovered : kCoveredSomewhere) : Sight::GOOD,
                    covered_light > 200 ? SightReason::GLARE : SightReason::COVERED};
    if (band_known && spot.sight != Sight::GOOD) {
        spot.sight = std::max(spot.sight, unclear.sight);
        consider(spot);
    }
    consider(unclear);
    // The clear road close to the car could be taken for the horizon, and fog for a spot.
    consider({std::min(spot.sight, Sight::REDUCED), spot.reason});
    return worst;
}

void SightCheck::Impl::decide(const Visibility& now, float dt) {
    for (size_t level : {1u, 2u}) {
        const bool bad = static_cast<size_t>(now.sight) >= level;
        as_bad[level] = bad ? as_bad[level] + dt : 0;
        better[level] = bad ? 0 : better[level] + dt;
    }
    Sight sight = shown.sight;
    if (as_bad[1] > 2) sight = std::max(sight, Sight::REDUCED);
    if (as_bad[2] > 2) sight = Sight::BLIND;
    if (sight == Sight::BLIND && better[2] > 3) sight = Sight::REDUCED;
    if (better[1] > 3) sight = Sight::GOOD;

    const bool other = now.reason != shown.reason && now.sight != Sight::GOOD;
    other_reason_for = other ? other_reason_for + dt : 0;
    if (sight == Sight::GOOD) shown = {};
    else if (shown.sight == Sight::GOOD || other_reason_for > 1.5f) shown = {sight, now.reason};
    else shown.sight = sight;
}

SightCheck::SightCheck() : impl_(std::make_unique<Impl>()) {}
SightCheck::~SightCheck() = default;

void SightCheck::reset() { *impl_ = Impl(); }

void SightCheck::setPose(const CameraPose& pose) { impl_->pose = pose; }

Visibility SightCheck::update(const Image& image, const EgoMotion& ego) {
    Impl& s = *impl_;
    if (!std::isfinite(image.t)) return s.shown;
    const double step = s.has_last ? image.t - s.last : 0;
    if (s.has_last && step == 0) return s.shown;
    const bool gap = step < 0 || step > 3;      // Clock set back or a pause
    if (gap) s.forget();
    const float dt = gap ? 0 : static_cast<float>(std::min(step, 1.0));
    s.last = image.t;
    s.has_last = true;

    const bool known = std::isfinite(ego.speed) && ego.speed_sigma < 3;
    const float speed = known ? ego.speed : 0;
    if (!s.looker.look(image, s.look)) {
        s.has_before = false;
        s.decide({Sight::BLIND, SightReason::NONE}, dt);
        return s.shown;
    }
    s.findBand(image);
    s.smooth(image, dt);
    s.watchCells(dt, speed);
    s.decide(s.judge(speed > 3), dt);
    std::swap(s.before, s.look);
    s.has_before = true;
    return s.shown;
}

} // namespace miles
