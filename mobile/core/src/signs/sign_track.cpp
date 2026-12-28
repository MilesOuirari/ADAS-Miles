#include "sign_track.hpp"
#include "miles/road.hpp"
#include <algorithm>
#include <cmath>

namespace miles {
namespace {

constexpr float kFocal = 930.0f;            // sizes are compared as if every camera had this focal length

/// Real sizes [m]. European round signs measure 0.42, 0.60 or 0.75 m, on motorways up to 1.2 m.
/// Town signs are 0.65 m high or somewhat more. Their width says less, because it shrinks when they are turned.
struct Sizes {
    double usual, spread, smallest, largest;
    std::array<double, 3> tries;            ///< While only one sighting is known
};
constexpr Sizes kRoundSizes{0.65, 0.25, 0.33, 1.55, {0.42, 0.65, 1.0}};
constexpr Sizes kBoardSizes{0.72, 0.20, 0.45, 1.30, {0.55, 0.72, 1.0}};
/// Town signs are rare, hardly ever do two with the same meaning stand near each other. So they may be further
/// from the forecast after a long step (times the usual reach), and their sightings may agree less.
constexpr float kRoundAgain = 2.0f, kBoardAgain = 3.0f;
constexpr float kRoundMisfit = 2.0f, kBoardMisfit = 3.0f;
constexpr const Sizes& sizesOf(bool board) { return board ? kBoardSizes : kRoundSizes; }

constexpr float  kNewLook = 0.4f;           // [m] driven before a sighting counts as a new one
constexpr size_t kLooks = 60;
constexpr float  kBigEnough = 24.0f;        // [px] digits are easy to read from here on
constexpr float  kSignMost = 3.0f;          // and count up to this much
constexpr float  kDigitsReadable = 20.0f;   // a limit has to be read at least once at this size,
constexpr float  kStripesReadable = 24.0f;  // an end sign at this one: from afar many striped things look alike
constexpr float  kBoardReadable = 20.0f;    // a yellow board at this one, of its height
constexpr float  kHint = 0.4f;              // share of a number that is worth mentioning
constexpr float  kPlateReadable = 16.0f;    // the small letters of plates need larger pictures than digits,
constexpr float  kPlateMost = 9.0f;         // so close looks count far more
constexpr float  kReach = 10.0f;            // [px] a sign may be this far, plus half its size, from where it is expected
constexpr float  kReachSize = 0.45f;        // and differ so much in size (natural logarithm)
constexpr float  kBoardWide = 1.55f;        // times its height
constexpr double kLongStep = 5.0;           // [m] driven without a sighting: the forecast becomes poor

struct Ray { double ahead, right, up; };    // to a point one metre in front of the lens, along the lens axis

/// Direction of a pixel in the axes of the car, undoing roll, pitch and yaw of the mount (see RoadView).
Ray rayOf(const Intrinsics& cam, const CameraPose& pose, float pitch_offset, float u, float v) {
    const float a = (u - cam.cx) / cam.fx, b = (v - cam.cy) / cam.fy;
    const float cr = std::cos(pose.roll), sr = std::sin(pose.roll);
    const float cp = std::cos(pose.pitch + pitch_offset), sp = std::sin(pose.pitch + pitch_offset);
    const float cy = std::cos(pose.yaw), sy = std::sin(pose.yaw);
    const float y1 = cr * a - sr * b, z2 = sr * a + cr * b;
    const float x1 = cp - sp * z2, z1 = sp + cp * z2;
    return {cy * x1 - sy * y1, sy * x1 + cy * y1, -z1};
}

struct Relative { double ahead, right; };

size_t likeliest(const Reading& r) {
    return static_cast<size_t>(std::max_element(r.sign.begin(), r.sign.end()) - r.sign.begin());
}

Relative seenFrom(const Spot& car, double x, double y) {
    const double c = std::cos(car.heading), s = std::sin(car.heading), dx = x - car.x, dy = y - car.y;
    return {c * dx + s * dy, c * dy - s * dx};
}

} // namespace

void SignTracker::Track::add(const Look& look, const Reading& reading) {
    if (looks.size() == kLooks) looks.erase(looks.begin() + kLooks / 4);     // keep the first ones: they fix the size
    looks.push_back(look);
    const float q = look.size / kBigEnough, w = std::clamp(q * q, 0.08f, kSignMost);
    for (size_t i = 0; i < kSignClasses; ++i) sum.sign[i] += w * reading.sign[i];
    weight += w;
    const size_t answer = likeliest(reading);
    ++votes[answer];
    nearest[answer] = std::max(nearest[answer], look.size);
    if (look.size >= kPlateReadable) {
        const float p = std::min(q * q, kPlateMost);
        for (size_t i = 0; i < PLATE_COUNT; ++i) sum.plate[i] += p * reading.plate[i];
        plate_weight += p;
    }
}

/// Size and place for which all sightings point to the same spot, weighted least squares.
void SignTracker::Track::fit(float camera_height) {
    const Sizes& real = sizesOf(board);
    double d = size > 0 ? size : real.usual;
    for (int round = 0; round < 3; ++round) {
        double sw = 0, px = 0, py = 0, gx = 0, gy = 0;
        const auto weightOf = [&](const Look& l) {
            const double far = d * std::hypot(l.gx, l.gy), e = far * std::hypot(1.0 / l.size, 0.04);
            return 1.0 / (e * e + 0.04);
        };
        for (const Look& l : looks) {
            const double w = weightOf(l);
            sw += w;
            px += w * l.x; py += w * l.y; gx += w * l.gx; gy += w * l.gy;
        }
        px /= sw; py /= sw; gx /= sw; gy /= sw;
        const double w0 = 1.0 / (real.spread * real.spread);
        double over = w0 * real.usual, under = w0;
        for (const Look& l : looks) {
            const double w = weightOf(l), ax = l.gx - gx, ay = l.gy - gy;
            over -= w * ((l.x - px) * ax + (l.y - py) * ay);
            under += w * (ax * ax + ay * ay);
        }
        d = std::clamp(over / under, 0.1, 5.0);
        x = px + d * gx;
        y = py + d * gy;
    }
    double sw = 0, up = 0, chi = 0;
    for (const Look& l : looks) {
        const double far = d * std::hypot(l.gx, l.gy), e = far * std::hypot(1.0 / l.size, 0.04), w = 1.0 / (e * e + 0.04);
        const double rx = l.x + d * l.gx - x, ry = l.y + d * l.gy - y;
        chi += w * (rx * rx + ry * ry);
        up += w * d * l.up;
        sw += w;
    }
    size = static_cast<float>(d);
    height = camera_height + static_cast<float>(up / sw);
    misfit = static_cast<float>(std::sqrt(chi / static_cast<double>(looks.size())));
}

/// Enough agreeing sightings of something that stood still?
bool SignTracker::judge(const Track& t, const Spot& car, PassedSign& out) const {
    const Sizes& real = sizesOf(t.board);
    if (t.looks.size() < 2 || t.size < real.smallest || t.size > real.largest || t.misfit > (t.board ? kBoardMisfit : kRoundMisfit)) return false;
    // It has to grow on the way. Two looks at each end keep a single wrong size from deciding.
    const size_t n = t.looks.size(), k = n < 4 ? 1 : 2;
    float before = 0, after = 0;
    for (size_t i = 0; i < k; ++i) {
        before += t.looks[i].size;
        after += t.looks[n - 1 - i].size;
    }
    size_t best = 0;
    for (size_t i = 1; i < kOtherClass; ++i) if (t.sum.sign[i] > t.sum.sign[best]) best = i;
    const float share = t.sum.sign[best] / t.weight;
    const float readable = t.board ? kBoardReadable : best == kEndClass ? kStripesReadable : kDigitsReadable;
    out.sure = after >= 1.25f * before && t.votes[best] >= 2 && t.sum.sign[best] >= 0.9f && share >= 0.7f && t.nearest[best] >= readable;
    if (!out.sure && (after < 1.1f * before || share < kHint)) return false;

    out.kmh = limitOf(best);
    out.town = t.board;
    out.confidence = share;
    out.plate = PLATE_NONE;
    out.plate_sure = false;
    if (t.plate_weight > 0) {
        const auto& p = t.sum.plate;
        const float for_us = (p[PLATE_NONE] + p[PLATE_INFO]) / t.plate_weight;
        const float exit = p[PLATE_OTHERS] / t.plate_weight;     // "Ausfahrt" looks much like "Lärmschutz"
        if (for_us > 0.6f && exit < 0.2f) {
            out.plate_sure = true;
        } else {
            const Plate kinds[] = {PLATE_WET, PLATE_OTHERS, PLATE_TIME};
            for (Plate q : kinds) if (p[q] > p[out.plate] || out.plate == PLATE_NONE) out.plate = q;
            out.plate_sure = p[out.plate] / t.plate_weight > 0.6f;
        }
        // Ends hardly ever have a plate. What cannot be read below one is most likely the word on the board of a zone.
        if (best == kEndClass && !out.plate_sure) {
            out.plate = PLATE_NONE;
            out.plate_sure = true;
        }
    }
    const Relative at = seenFrom(car, t.x, t.y);
    out.right = static_cast<float>(at.right);
    out.height = t.height;
    out.driven = car.driven + at.ahead;
    return true;
}

bool SignTracker::following() const {
    return std::any_of(tracks_.begin(), tracks_.end(), [](const Track& t) { return likeliest(t.sum) != kOtherClass; });
}

std::vector<PassedSign> SignTracker::update(const Intrinsics& cam, const CameraPose& pose, float pitch_offset, const Spot& car,
                                            const std::vector<Disc>& discs, const std::vector<Reading>& readings) {
    const float zoom = kFocal / cam.fx;
    const RoadView view{cam, pose, pitch_offset};

    // Where should the known signs be now?
    struct Pair { size_t track, disc; float cost; };
    std::vector<Pair> pairs;
    for (size_t i = 0; i < tracks_.size(); ++i) {
        const Track& t = tracks_[i];
        // After a single sighting the real size is unknown: try small, usual and large signs.
        const std::array<double, 3> sizes = t.looks.size() == 1 ? sizesOf(t.board).tries
                                                                : std::array<double, 3>{t.size, t.size, t.size};
        const size_t number = car.driven - t.last_seen > kLongStep ? likeliest(t.sum) : kOtherClass;
        for (size_t k = 0; k < (t.looks.size() == 1 ? 3u : 1u); ++k) {
            const Look& l = t.looks.back();
            const bool   one = t.looks.size() == 1;
            const Relative at = seenFrom(car, one ? l.x + sizes[k] * l.gx : t.x, one ? l.y + sizes[k] * l.gy : t.y);
            const float  high = one ? pose.height + static_cast<float>(sizes[k]) * l.up : t.height;
            float u = 0, v = 0;
            if (at.ahead < 1.0 || !view.toPixel(static_cast<float>(at.ahead), static_cast<float>(at.right), high, u, v)) continue;
            const float d = cam.fx * static_cast<float>(sizes[k] / at.ahead);
            for (size_t j = 0; j < discs.size(); ++j) {
                if (discs[j].board() != t.board) continue;
                const float off = std::hypot(discs[j].x - u, discs[j].y - v) / (kReach / zoom + 0.5f * (t.board ? kBoardWide : 1.0f) * d);
                const float grown = std::fabs(std::log(discs[j].d / d)) / kReachSize;
                // After a long step the same number close by is taken for the same sign.
                const float allowed = number != kOtherClass && likeliest(readings[j]) == number ? (t.board ? kBoardAgain : kRoundAgain) : 1.0f;
                if (off < allowed && grown < allowed) pairs.push_back({i, j, off + grown});
            }
        }
    }
    std::sort(pairs.begin(), pairs.end(), [](const Pair& a, const Pair& b) { return a.cost < b.cost; });

    std::vector<bool> track_used(tracks_.size(), false), disc_used(discs.size(), false);
    const auto lookAt = [&](const Disc& d) {
        const Ray    r = rayOf(cam, pose, pitch_offset, d.x, d.y);
        const double far = cam.fx / d.d, c = std::cos(car.heading), s = std::sin(car.heading);
        Look l;
        l.x = car.x;
        l.y = car.y;
        l.gx = far * (c * r.ahead - s * r.right);
        l.gy = far * (s * r.ahead + c * r.right);
        l.up = static_cast<float>(far * r.up);
        l.size = d.d * zoom;
        return l;
    };
    for (const Pair& p : pairs) {
        if (track_used[p.track] || disc_used[p.disc]) continue;
        track_used[p.track] = disc_used[p.disc] = true;
        Track& t = tracks_[p.track];
        t.last_seen = car.driven;
        if (car.driven - t.last_look < kNewLook) continue;             // standing in front of it teaches nothing new
        t.last_look = car.driven;
        t.add(lookAt(discs[p.disc]), readings[p.disc]);
        t.fit(pose.height);
    }
    for (size_t j = 0; j < discs.size(); ++j) {
        if (disc_used[j] || readings[j].sign[kOtherClass] > 0.95f) continue;
        Track t;
        t.board = discs[j].board();
        t.last_look = t.last_seen = car.driven;
        t.add(lookAt(discs[j]), readings[j]);
        t.fit(pose.height);
        tracks_.push_back(std::move(t));
    }

    std::vector<PassedSign> passed;
    for (size_t i = 0; i < tracks_.size();) {
        const Track& t = tracks_[i];
        const Relative at = seenFrom(car, t.x, t.y);
        const bool gone = at.ahead < 0.5, lost = car.driven - t.last_seen > 80;
        PassedSign p;
        if (gone && judge(t, car, p)) passed.push_back(p);
        if (gone || lost) tracks_.erase(tracks_.begin() + static_cast<std::ptrdiff_t>(i)); else ++i;
    }
    return passed;
}

} // namespace miles
