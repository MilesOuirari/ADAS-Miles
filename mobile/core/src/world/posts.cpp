#include "posts.hpp"
#include <algorithm>
#include <cmath>

namespace miles {
namespace world {
namespace {

constexpr double kPi         = 3.14159265358979;
constexpr float kHousing     = 0.9f, kHousingWidth = 0.32f;       ///< Usual light with three lamps [m]
constexpr float kSizeSpread  = 0.22f;      ///< Of that height, relative
constexpr float kSameSize    = 2.5f, kSameGround = 1.5f;          ///< Looks share the error of a size or of the ground: each counts less
constexpr float kNewLight    = 0.56f, kKnownLight = 0.35f;        ///< Least score of a light, and of one that is known already
constexpr float kInside      = 0.5f;       ///< Share of the smaller one of two boxes that shows the same light
constexpr float kLowest      = 0.6f, kHighest = 9.0f;             ///< Middle of a light above the road [m]
constexpr float kLowestNew   = 1.8f;       ///< Of one that is not known yet: rear lamps of cars hang lower than the lens
constexpr float kPlate       = 1.1f, kPlateSpread = 0.6f;         ///< Width of signs, from 0.6 m to boards of 2 m [m], relative
constexpr float kNod         = 0.0045f;    ///< Error of the camera angle in one look [rad]
constexpr float kPitchError  = 0.0055f;    ///< Of the ground below something, hills included [rad]
constexpr float kKerb        = 0.10f;      ///< Pavements and grass are higher than the road [m]
constexpr float kUneven      = 0.15f;      ///< Ground below masts, higher or lower than expected [m]
constexpr float kFitting     = 14.0f;      ///< Largest misfit of the same thing
constexpr float kFarMast     = 40.0f, kFarLight = 110.0f;         ///< [m]
constexpr float kLampHeight  = 7.5f;       ///< Usual height of a street lamp [m]
constexpr float kLampFrom    = 3.8f;       ///< A mast this high without a sign carries a lamp [m]
constexpr float kLampSure    = 6.0f;       ///< [m]
constexpr float kNewView     = 3.0f;       ///< Own way after which a distance is measured anew [m]
constexpr float kBehind      = 20.0f;      ///< Passed this far away, a thing is dropped [m]
constexpr float kGroundSeen  = 0.2f;       ///< Evidence from which the ground below something counts
constexpr float kFromEdge    = 0.8f;       ///< Masts stand nearer to the edge of the road than this, or beyond it [m]
constexpr float kClearance   = 4.5f;       ///< Lights hang at least this high above a road, so that lorries pass below [m]
constexpr float kFurther     = 2.5f;       ///< If that needs a distance so many times as large, it is no light above our road
constexpr float kEndError    = 4.0f;       ///< [m]
constexpr float kOurs        = 1.1f;       ///< Half the width that the car takes, with some room [m]
constexpr float kFresh       = 0.3f;       ///< Boxes of vehicles older than this are elsewhere now [s]
constexpr double kColourLife = 1.0, kDarkGreen = 0.5;             ///< An old colour is never shown longer than this, green at night [s]
constexpr double kLookApart  = 0.5;        ///< Way between two looks at a post that are compared [m]
constexpr size_t kLooksKept  = 24, kSettledLooks = 4;
constexpr double kSettledWay = 6.0;        ///< Way on which these looks were made [m]
constexpr double kAside = 0.05, kAsideFar = 0.006, kStray = 0.4;       ///< Usual error of a direction: [m], per metre of distance; allowed part of it
constexpr double kFollowed   = 1.0;        ///< A light must be followed this long at night before it is shown [s]
constexpr double kLostAfter  = 4.0;        ///< At night no colour is shown after so much way without a look: what we passed or lost is elsewhere [m]
constexpr int    kAgree      = 3, kDarkAgree = 5;                 ///< Looks in a row that make a colour, by day and at night
constexpr float  kClear      = 0.7f;       ///< Looks less sure of the colour than this say nothing about it
constexpr double kTogether   = 1.0, kDarkTogether = 2.0;          ///< These looks lie within this time [s]
constexpr double kFollows    = 3.0;        ///< Yellow comes this soon after the last sure look at the colour before it [s]
constexpr double kLongYellow = 5.0;        ///< Yellow takes three seconds; longer it is an overexposed red or a light out of order [s]
constexpr double kInPicture  = 0.3;        ///< A light not found for so long is hidden, or never was one [s]
constexpr double kFlicker    = 0.4;        ///< LED lights look dark in some pictures [s]
constexpr double kChoice     = 0.3;        ///< Another light must fit this long before it becomes ours [s]
constexpr float  kBeside     = 6.5f;       ///< Our light stands no further from the middle of our lane [m]
constexpr float  kLeftEdge   = 1.75f;      ///< What is further left than this is not in our lane [m]

/// Sizes, feet and directions are wrong in the same way as long as we stand at the same place: from there
/// a second look tells little. Returns the factor for its uncertainty.
float repeated(const Place& car, Place& from) {
    const double way = std::hypot(car.u - from.u, car.v - from.v);
    if (way > kNewView) from = car;
    return 1 / std::sqrt(std::min(1.0f, 0.02f + static_cast<float>(way) / kNewView));
}

void believe(float& belief, float strength) { belief += (1 - belief) * strength; }

/// Something at that place, `z` above the road, would be seen in this look: inside of it and not behind a vehicle.
bool wouldBeSeen(const SightPlane& sight, const SceneLook& look, float x, float y, float z) {
    if (look.columns < 1) return false;                           // lights only: nobody knows which part was looked at
    const SightPlane::Cell ground = sight.at(x, y);
    const int column = static_cast<int>(std::lround(ground.c / ground.w)), row = static_cast<int>(std::lround(ground.r / ground.w - z / x / sight.rowAngle()));
    if (column < 3 || row < 3 || column > look.columns - 4 || row > look.rows - 4) return false;
    return static_cast<Surface>(look.surface[static_cast<size_t>(row * look.columns + column)]) != Surface::MOVING;
}

/// The rear lamps of a vehicle, which look like a red light by night: on a rising road they seem to hang high.
bool onVehicle(const Box& light, const std::vector<Track>& tracks) {
    const float u = (light.x0 + light.x1) / 2, v = (light.y0 + light.y1) / 2;
    return std::any_of(tracks.begin(), tracks.end(), [&](const Track& o) {
        return o.cls != ObjClass::PERSON && o.unseen < kFresh && u > o.box.x0 && u < o.box.x1 && v > (o.box.y0 + o.box.y1) / 2 && v < o.box.y1;
    });
}

/// The usable lights, best first. Large ones are often found again inside their own housing: that is no second light.
std::vector<const SeenLight*> separate(const std::vector<SeenLight>& all) {
    std::vector<const SeenLight*> order, out;
    for (const SeenLight& l : all)
        if (l.box.width() > 0.5f && l.box.height() > 1 && l.score >= kKnownLight && std::isfinite(l.box.x0 + l.box.y0 + l.box.x1 + l.box.y1 + l.score)) order.push_back(&l);
    std::stable_sort(order.begin(), order.end(), [](const SeenLight* a, const SeenLight* b) { return a->score > b->score; });
    for (const SeenLight* l : order) {
        const Box& b = l->box;
        const bool inside = std::any_of(out.begin(), out.end(), [&](const SeenLight* o) {
            const float w = std::min(b.x1, o->box.x1) - std::max(b.x0, o->box.x0), h = std::min(b.y1, o->box.y1) - std::max(b.y0, o->box.y0);
            return w > 0 && h > 0 && w * h > kInside * std::min(b.width() * b.height(), o->box.width() * o->box.height());
        });
        if (!inside) out.push_back(l);
    }
    return out;
}

/// Distance of a mast whose foot is seen on the ground, 0 = not known.
float standsAt(const Upright& a, const SightPlane& sight, float& sigma) {
    if (a.foot < 0) return 0;
    const float down = sight.ray(a.column, a.foot).down;
    if (!(down > 0.01f)) return 0;
    const float range = (sight.height() - (a.beside ? kKerb : 0)) / down;
    sigma = range / sight.height() * std::hypot(range * std::hypot(kPitchError, 0.4f * sight.rowAngle()), kUneven) + 0.2f;
    return range;
}

/// Something else than road was seen there.
bool notRoad(const GroundField& field, double u, double v) {
    const GroundField::Sample s = field.sample(u, v);
    return s.seen > kGroundSeen && s.road < 0.5f;
}

/// Lamps often hang from wires above the middle of a street. Whatever is seen on our way or between the
/// edges of our road, it does not stand there.
bool onOurRoad(const SightedPlace& p, const Place& car, const std::vector<Section>& road, const GroundField& field) {
    if (road.empty()) return false;
    // Behind the car in front the road is hidden, but it goes on. Only where something else is seen it does not.
    const auto ended = [&](const Section& s) { return notRoad(field, s.at.u, s.at.v); };
    double x, y;
    car.in(p.u(), p.v(), x, y);
    // The further away, the less is known where our way leads.
    const double ours = std::min(kOurs + 0.04 * std::max(0.0, x), 1.9);
    double best = 1, off = kInf;
    const Section* at = nullptr;
    for (const Section& s : road) {
        s.at.in(p.u(), p.v(), x, y);
        if (std::fabs(x) < best) { best = std::fabs(x); off = y; at = &s; }
    }
    if (at) {
        // What stands behind the end of the road may seem to stand a little before it.
        for (const Section* s = at; s <= &road.back() && s->way < at->way + kEndError; ++s) if (ended(*s)) return false;
        const bool edges = at->left.state == Side::EDGE && at->right.state == Side::EDGE;
        return std::fabs(off) < ours || (edges && off > kFromEdge - at->left.off && off < at->right.off - kFromEdge);
    }
    road.back().at.in(p.u(), p.v(), x, y);
    return x > 0 && std::fabs(y) < ours && !ended(road.back());
}

/// There is road below it and to both sides: a lamp on a wire, or something in the back window of a car.
bool amidRoad(const SightedPlace& p, const Place& car, const GroundField& field) {
    for (double aside : {-1.2, -0.6, 0.0, 0.6, 1.2}) {
        const GroundField::Sample s = field.sample(p.u() - aside * std::sin(car.h), p.v() + aside * std::cos(car.h));
        if (s.seen < kGroundSeen || s.road < 0.7f) return false;
    }
    for (double behind = 1; behind <= kEndError; ++behind) if (notRoad(field, p.u() + behind * std::cos(car.h), p.v() + behind * std::sin(car.h))) return false;
    return true;
}

} // namespace

void ColourKeeper::see(Time t, LightColour colour, float score, bool dark) {
    if (colour == LightColour::UNKNOWN || !(score >= kClear)) {
        if (dark && looks_ > 0) --looks_;
        return;
    }
    if (t > last_ + life_) shown_ = LightColour::UNKNOWN;
    // Street lamps are yellow, too.
    const LightColour before = t < last_ + kFollows ? sure_ : LightColour::UNKNOWN;
    if (dark && colour != before && ((colour == LightColour::YELLOW && before != LightColour::GREEN) || (colour == LightColour::RED_YELLOW && before != LightColour::RED))) return;
    if (colour == shown_) { last_ = t; looks_ = 0; return; }
    if (colour == LightColour::OFF && shown_ != LightColour::UNKNOWN && t < last_ + kFlicker) return;
    if (colour != next_ || t > first_ + (dark ? kDarkTogether : kTogether)) looks_ = 0;
    if (looks_ == 0) first_ = t;
    next_ = colour;
    if (++looks_ < (dark ? kDarkAgree : kAgree)) return;
    shown_ = sure_ = colour;
    life_ = dark && colour == LightColour::GREEN ? kDarkGreen : kColourLife;
    since_ = last_ = t;
    looks_ = 0;
}

LightColour ColourKeeper::at(Time t) const {
    // While the looks speak for another colour neither is shown.
    const bool yellow = shown_ == LightColour::YELLOW || shown_ == LightColour::RED_YELLOW;
    if (t > last_ + life_ || looks_ + 1 >= kAgree || (yellow && t > since_ + kLongYellow)) return LightColour::UNKNOWN;
    return shown_;
}

void Posts::look(Time t, const Place& car, const SightPlane& sight, const SceneLook& look, const std::vector<Track>& tracks, uint32_t& next_id) {
    lens_ = sight.height();
    const std::vector<Upright> all = findUprights(look);
    lights(t, car, sight, look, all, tracks, next_id);
    if (look.columns > 0) masts(t, car, sight, look, all, next_id);
}

void Posts::lights(Time t, const Place& car, const SightPlane& sight, const SceneLook& look, const std::vector<Upright>& all,
                   const std::vector<Track>& tracks, uint32_t& next_id) {
    struct Seen { SightPlane::Ray ray; float tall, range, range_sigma, shared, angle_sigma; const SeenLight* light; };
    std::vector<Seen> seen;
    for (const SeenLight* found : separate(look.lights)) {
        const SeenLight& l = *found;
        const float h = l.box.height();
        const float u = (l.box.x0 + l.box.x1) / 2, v = (l.box.y0 + l.box.y1) / 2;
        const SightPlane::Ray mid = sight.pixel(u, v), top = sight.pixel(u, l.box.y0), low = sight.pixel(u, l.box.y1);
        const float tall = low.down - top.down;
        if (!(tall > 1e-4f)) continue;
        const float range = kHousing / tall;
        // A box is wrong by about a pixel at each end.
        const float spread = std::hypot(kSizeSpread, 1.4f / h);
        const float up = sight.height() - mid.down * range;
        if (range > kFarLight || up < kLowest || up > kHighest) continue;
        Seen s{mid, tall, range, range * spread, kSameSize, std::hypot(kNod, 0.7f * tall / h), &l};
        // Housings differ in size; the foot of its mast, right below it, knows better.
        for (const Upright& a : all) {
            float sigma = 0;
            const float foot = a.mast ? standsAt(a, sight, sigma) : 0;
            if (foot <= 0 || std::fabs(foot - range) > 2 * range * spread + 2 * sigma) continue;
            const SightPlane::Ray end = sight.ray(a.column, a.top);
            const float row = sight.rowAngle();
            if (std::fabs(end.right - mid.right) > 1.5f * sight.columnAngle() || end.down < low.down - 3 * row || end.down > low.down + 3 * row) continue;
            join(s.range, s.range_sigma, foot, sigma);
            s.shared = kSameGround;
            break;
        }
        if (look.columns > 0) {
            const auto cell = [&](float at, float from, float size, int cells) { return static_cast<int>((at - from) / size * static_cast<float>(cells)); };
            const float told = sight.told(look, cell(u, look.area.x0, look.area.width(), look.columns), cell(l.box.y0, look.area.y0, look.area.height(), look.rows),
                                          cell(v, look.area.y0, look.area.height(), look.rows));
            if (told > 0) join(s.range, s.range_sigma, told, kToldError * told);
        }
        seen.push_back(s);
    }
    const auto sighted = [&](Light& l, const Seen& s) {
        double x, y;
        car.in(l.place.u(), l.place.v(), x, y);
        const float ahead = std::max(1.0f, static_cast<float>(x));
        l.sight = {s.ray.right - static_cast<float>(y) / ahead, s.ray.down - (sight.height() - l.place.z()) / ahead, s.tall * ahead};
        l.last = car;
        l.dark = s.light->dark;
        l.seen = t;
        // Not yellow: at night that is what street lamps look like.
        l.hint = s.light->colour == LightColour::RED || s.light->colour == LightColour::GREEN ? s.light->colour : LightColour::UNKNOWN;
    };
    struct Pair { float cost; size_t light, seen; };
    std::vector<Pair> pairs;
    for (size_t i = 0; i < lights_.size(); ++i) for (size_t j = 0; j < seen.size(); ++j) {
        const Seen& s = seen[j];
        float cost = lights_[i].place.misfit(car, sight.height(), s.ray.right, s.ray.down, s.angle_sigma), ahead;
        const float sigma = lights_[i].place.sigmaAhead(car, ahead), off = std::log(s.range / std::max(1.0f, ahead));
        const float loose = s.range_sigma / s.range, rough = sigma / std::max(1.0f, ahead);
        cost += off * off / (loose * loose + rough * rough);
        if (cost < kFitting) pairs.push_back({cost, i, j});
    }
    std::sort(pairs.begin(), pairs.end(), [](const Pair& a, const Pair& b) { return a.cost < b.cost; });
    std::vector<char> used(lights_.size()), taken(seen.size());
    for (const Pair& p : pairs) {
        if (used[p.light] || taken[p.seen]) continue;
        used[p.light] = taken[p.seen] = 1;
        Light& l = lights_[p.light];
        const Seen& s = seen[p.seen];
        const float again = repeated(car, l.from);
        l.place.direction(car, sight.height(), s.ray.right, s.ray.down, s.angle_sigma * again);
        l.place.distance(car, s.range, s.range_sigma * s.shared * again);
        believe(l.belief, 0.35f * std::min(1.0f, s.light->score));
        ++l.looks;
        sighted(l, s);
        l.colour.see(t, s.light->colour, s.light->colour_score, s.light->dark);
        l.coloured = l.coloured || l.colour.at(t) != LightColour::UNKNOWN;
        (s.light->arrow < 0 ? l.left : s.light->arrow > 0 ? l.right : l.straight) += s.light->score;
    }
    for (size_t i = 0; i < lights_.size(); ++i) {
        if (used[i]) continue;
        // Not found although it should be in the picture.
        double x, y;
        car.in(lights_[i].place.u(), lights_[i].place.v(), x, y);
        if (x > 4 && x < 60 && wouldBeSeen(sight, look, static_cast<float>(x), static_cast<float>(y), lights_[i].place.z())) lights_[i].belief *= x < 30 ? 0.75f : 0.9f;
    }
    for (size_t j = 0; j < seen.size(); ++j) {
        const Seen& s = seen[j];
        if (taken[j] || s.light->score < kNewLight || sight.height() - s.ray.down * s.range < kLowestNew || onVehicle(s.light->box, tracks)) continue;
        Light l{next_id++, SightedPlace(car, sight.height(), s.ray.right, s.ray.down, s.range, s.range_sigma), car.h + kPi, 0, 0, 0, car, 0, 0, 0, {}, false};
        l.belief = 0.3f * s.light->score;
        l.looks = 1;
        l.born = t;
        sighted(l, s);
        l.colour.see(t, s.light->colour, s.light->colour_score, s.light->dark);
        l.coloured = l.colour.at(t) != LightColour::UNKNOWN;
        (s.light->arrow < 0 ? l.left : s.light->arrow > 0 ? l.right : l.straight) += s.light->score;
        lights_.push_back(l);
    }
}

void Posts::masts(Time t, const Place& car, const SightPlane& sight, const SceneLook& look, const std::vector<Upright>& all, uint32_t& next_id) {
    const float lens = sight.height(), bearing = std::hypot(0.003f, 0.35f * sight.columnAngle());
    std::vector<char> used(posts_.size());
    for (const Upright& a : all) {
        const float middle = a.plate ? (a.plate_top + a.plate_bottom) / 2 : a.foot >= 0 ? a.foot : a.top;
        const SightPlane::Ray ray = sight.ray(a.column, middle);
        // Distance from the foot on the road, else from the usual size of a sign.
        float sigma = 0, range = standsAt(a, sight, sigma);
        if (a.foot < 0 && a.plate && a.plate_width >= 2) {
            range = kPlate / (a.plate_width * sight.columnAngle());
            sigma = kPlateSpread * range;
        } else if (a.foot < 0 && a.lamp && !a.plate && !a.cut) {
            const float up = -sight.ray(a.column, a.top).down;
            if (up > 0.08f) { range = (kLampHeight - lens) / up; sigma = 0.3f * range; }
        }
        const float lowest = a.plate ? a.plate_bottom - 0.5f : a.low;
        if (const float told = sight.told(look, static_cast<int>(std::lround(a.column)), static_cast<int>(a.top + 0.5f), static_cast<int>(lowest)); told > 0) {
            // A bare mast without a foot stays away: what looks like one is too often something else.
            if (range > 0) join(range, sigma, told, kToldError * told);
            else if (a.plate || a.lamp) { range = told; sigma = kToldError * told; }
        }
        size_t best = posts_.size();
        float  cost = kFitting;
        for (size_t i = 0; i < posts_.size(); ++i) {
            if (used[i]) continue;
            const Post& p = posts_[i];
            double x, y;
            car.in(p.place.u(), p.place.v(), x, y);
            if (x < 1.5) continue;
            float ahead;
            const float rough = p.place.sigmaAhead(car, ahead);
            float c = p.place.misfit(car, lens, ray.right, a.plate && p.is_sign > 0 ? ray.down : NAN, bearing + 0.1f / static_cast<float>(x));
            if (range > 0) c += (range - ahead) * (range - ahead) / (sigma * sigma + rough * rough + 0.25f);
            if (c < cost) { cost = c; best = i; }
        }
        if (best == posts_.size()) {
            if (range <= 0 || range > kFarMast || (!a.mast && !a.plate && !a.lamp)) continue;
            posts_.push_back({next_id++, SightedPlace(car, lens, ray.right, ray.down, range, sigma), car.h + kPi});
            posts_.back().from = car;
            used.push_back(0);
        } else {
            const float again = repeated(car, posts_[best].from);
            posts_[best].place.direction(car, lens, ray.right, a.plate ? ray.down : NAN, bearing * again);
            if (range > 0) posts_[best].place.distance(car, range, sigma * kSameGround * again);
        }
        Post& p = posts_[best];
        used[best] = 1;
        believe(p.belief, a.foot >= 0 ? 0.35f : 0.15f);
        ++p.looks;
        p.seen = t;
        if (p.looks_from.empty() || std::hypot(car.u - p.looks_from.back().u, car.v - p.looks_from.back().v) > kLookApart) {
            if (p.looks_from.size() >= kLooksKept) p.looks_from.erase(p.looks_from.begin());
            p.looks_from.push_back({car.u, car.v, car.h + std::atan(ray.right)});
        }
        float ahead;
        const float rough = p.place.sigmaAhead(car, ahead), w = 1 / (0.05f + rough * rough / 25 + ahead * ahead * 1e-4f);
        const float up = lens - sight.ray(a.column, a.top).down * ahead;
        // Of a mast that goes on above the picture only the least height is known.
        if (!a.cut || up > p.top) { const float k = a.cut ? 1 : w / (p.weight + w); p.top += k * (up - p.top); p.weight = std::min(p.weight + w, 60.0f); }
        if (a.plate) {
            const float low = lens - sight.ray(a.column, a.plate_bottom).down * ahead, wide = a.plate_width * sight.columnAngle() * ahead, k = w / (p.plate_weight + w);
            p.plate_bottom += k * (low - p.plate_bottom);
            p.plate_width += k * (wide - p.plate_width);
            p.plate_weight = std::min(p.plate_weight + w, 60.0f);
        }
        (a.plate ? p.is_sign : a.lamp ? p.is_lamp : p.is_mast) += 1;
    }
    for (size_t i = 0; i < posts_.size(); ++i) {
        if (used[i]) continue;
        double x, y;
        car.in(posts_[i].place.u(), posts_[i].place.v(), x, y);
        if (x > 4 && x < 25 && wouldBeSeen(sight, look, static_cast<float>(x), static_cast<float>(y), std::min(1.0f, 0.5f * posts_[i].top))) posts_[i].belief *= 0.8f;
    }
}

/// Houses, fences, trees and people look like posts for some moments, and the distance of a single look is a guess. But as
/// we drive past only something narrow that stands where we have put it is seen exactly in that direction every time.
bool Posts::settled(const Post& p) {
    const std::vector<Place>& all = p.looks_from;
    if (all.size() < kSettledLooks || std::hypot(all.back().u - all.front().u, all.back().v - all.front().v) < kSettledWay) return false;
    double sum = 0;
    for (const Place& from : all) {
        double ahead, aside;
        from.in(p.place.u(), p.place.v(), ahead, aside);
        const double usual = kAside + kAsideFar * std::max(2.0, ahead);
        sum += aside * aside / (usual * usual);
    }
    return sum < kStray * kStray * static_cast<double>(all.size());
}

void Posts::forget(const Place& car) {
    const auto gone = [&](const SightedPlace& p, float belief, float lower_end) {
        double x, y;
        car.in(p.u(), p.v(), x, y);
        const bool driven_over = x > -5 && x < 2 && std::fabs(y) < kOurs && lower_end < 3;
        return belief < 0.05f || x < -kBehind || std::hypot(x, y) > 150 || driven_over;
    };
    lights_.erase(std::remove_if(lights_.begin(), lights_.end(), [&](const Light& l) { return gone(l.place, l.belief, l.place.z() - kHousing / 2); }), lights_.end());
    posts_.erase(std::remove_if(posts_.begin(), posts_.end(), [&](const Post& p) { return gone(p.place, p.belief, 0); }), posts_.end());
    // Two entries for one thing: they come close to each other but are never seen in the same picture.
    const auto merge = [](auto& all, float near, auto same) {
        for (size_t i = 0; i < all.size(); ++i) for (size_t j = i + 1; j < all.size();) {
            auto &a = all[i], &b = all[j];
            const double d = std::hypot(a.place.u() - b.place.u(), a.place.v() - b.place.v());
            if (d < near + 0.5 * std::min(3.0f, a.place.sigma() + b.place.sigma()) && a.seen != b.seen && same(a, b)) {
                if (b.looks > a.looks) { const uint32_t id = a.id; a = b; a.id = id; }
                all.erase(all.begin() + static_cast<long>(j));
            } else ++j;
        }
    };
    merge(lights_, 0.5f, [](const Light& a, const Light& b) { return std::fabs(a.place.z() - b.place.z()) < 0.8f; });
    merge(posts_, 0.8f, [](const Post&, const Post&) { return true; });
}

/// Ours is the nearest one that stands at the right edge of our lane or hangs above it. If the lights
/// there do not show the same we do not know which one counts.
void Posts::judge(Time t, const std::vector<Section>& road) {
    struct Choice { size_t light; float way, off; };
    std::vector<Choice> all, seen;                                // Lights that could be ours, and those in our picture that may contradict
    const auto turns = [](const Light& l) { return std::max(l.left, l.right) > l.straight; };
    for (size_t i = 0; i < lights_.size(); ++i) {
        const Light& l = lights_[i];
        if (l.belief < 0.5f || l.looks < 3 || road.empty()) continue;
        float best = 4, off = 0, way = -1;
        for (const Section& s : road) {
            double x, y;
            s.at.in(l.place.u(), l.place.v(), x, y);
            if (std::fabs(x) < best) { best = static_cast<float>(std::fabs(x)); off = static_cast<float>(y); way = s.way; }
        }
        // Beyond the part of the road that was seen the direction there goes on.
        double x, y;
        road.back().at.in(l.place.u(), l.place.v(), x, y);
        if (x > best && x < 60) { off = static_cast<float>(y); way = road.back().way + static_cast<float>(x); }
        if (way < 2) continue;
        const bool above = l.place.z() > 4.2f;
        if (l.coloured && (above ? std::fabs(off) < 2.6f : off > 0.8f && off < kBeside)) all.push_back({i, way, off});
        if (off > -kLeftEdge && off < kBeside && !turns(l) && t < l.seen + kInPicture) seen.push_back({i, way, off});
    }
    uint32_t choice = 0;
    if (!all.empty()) {
        const float first = std::min_element(all.begin(), all.end(), [](const Choice& a, const Choice& b) { return a.way < b.way; })->way;
        const Choice* best = nullptr;
        bool clear = true;
        for (const Choice& c : all) {
            const Light& l = lights_[c.light];
            if (c.way > first + 6 || turns(l)) continue;
            if (best && lights_[best->light].colour.at(t) != l.colour.at(t)) clear = false;
            if (!best || std::fabs(c.off - 2.2f) < std::fabs(best->off - 2.2f)) best = &c;
        }
        // Where a light stands is known to some metres only. So none that we see at this junction may contradict it, not even
        // one whose colour is not sure: near lights are often too bright for that.
        const LightColour ours = best ? lights_[best->light].colour.at(t) : LightColour::UNKNOWN;
        for (const Choice& c : seen) {
            const Light& l = lights_[c.light];
            if (ours == LightColour::UNKNOWN || c.way > 1.25f * best->way + 5) continue;
            const LightColour sure = l.colour.at(t), other = sure == LightColour::UNKNOWN ? l.hint : sure;
            if (other != LightColour::UNKNOWN && other != LightColour::OFF && other != ours) clear = false;
        }
        if (best && clear) choice = lights_[best->light].id;
    }
    if (choice != wanted_) { wanted_ = choice; wanted_since_ = t; }
    if (t >= wanted_since_ + kChoice) ours_ = wanted_;
}

void Posts::publish(Time t, const Place& car, const std::vector<Section>& road, const GroundField& field, std::vector<Thing>& out) const {
    const auto place = [&](const SightedPlace& p, Thing& o) {
        double x, y;
        car.in(p.u(), p.v(), x, y);
        o.x = static_cast<float>(x);
        o.y = static_cast<float>(y);
        // Far things may stand some metres off, that does not matter there.
        const float allowed = 0.8f + 0.06f * std::max(0.0f, o.x);
        return std::clamp(1.75f - 0.75f * p.sigma() / allowed, 0.0f, 1.0f);
    };
    for (const Light& l : lights_) {
        // At night street lamps, windows and signs look like lights: only one that has shown its colour is one.
        // What is larger and further away than a light does not stay where it was put as we drive.
        if (l.looks < 2 || (l.dark && (!l.coloured || t < l.born + kFollowed))) continue;
        Thing o;
        o.id = l.id;
        o.kind = ThingKind::TRAFFIC_LIGHT;
        o.confidence = l.belief * place(l.place, o);
        o.width = o.depth = kHousingWidth;
        o.bottom = std::max(0.3f, l.place.z() - kHousing / 2);
        if (t < l.seen + kInPicture) o.sight = l.sight;
        if (o.x > 6 && o.bottom < kClearance && std::fabs(o.y) < kOurs + 0.02f * o.x && onOurRoad(l.place, car, road, field)) {
            // It cannot stand on our way, so it hangs: further away and higher on the same line of sight.
            const float up = o.bottom + kHousing / 2 - lens_, times = up > 0 ? (kClearance + kHousing / 2 - lens_) / up : kInf;
            if (times > kFurther) continue;
            o.x *= times;
            o.y *= times;
            o.sight.height *= times;
            o.bottom = kClearance;
        }
        o.height = o.bottom + kHousing;
        o.heading = static_cast<float>(std::remainder(l.face - car.h, 2 * kPi));
        o.colour = l.dark && std::hypot(car.u - l.last.u, car.v - l.last.v) > kLostAfter ? LightColour::UNKNOWN : l.colour.at(t);
        o.arrow = l.left > l.straight && l.left > l.right ? -1 : l.right > l.straight ? 1 : 0;
        o.ours = l.id == ours_;
        out.push_back(o);
    }
    for (const Post& p : posts_) {
        if (!settled(p) || p.top < 0.5f || onOurRoad(p.place, car, road, field) || amidRoad(p.place, car, field)) continue;
        Thing o;
        o.id = p.id;
        o.confidence = p.belief * place(p.place, o);
        o.height = std::min(12.0f, p.top);
        if (p.is_sign > 0.4f * (p.is_lamp + p.is_mast + p.is_sign)) {
            o.kind = ThingKind::SIGN;
            o.bottom = std::clamp(p.plate_bottom, 0.0f, std::max(0.0f, p.top - 0.2f));
            o.width = std::clamp(p.plate_width, 0.3f, 6.0f);
            o.depth = 0.1f;
            o.heading = static_cast<float>(std::remainder(p.face - car.h, 2 * kPi));
        } else {
            const bool lamp = (p.is_lamp > 0.3f * (p.is_lamp + p.is_mast) && p.top > kLampFrom) || p.top > kLampSure;
            o.kind = lamp ? ThingKind::STREET_LAMP : ThingKind::POLE;
            o.width = o.depth = 0.15f;
            o.bottom = 0;
        }
        out.push_back(o);
    }
}

} // namespace world
} // namespace miles
