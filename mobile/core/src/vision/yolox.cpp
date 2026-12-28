#include "yolox.hpp"
#include <algorithm>
#include <cmath>
#include <tuple>

namespace miles::yolox {
namespace {

constexpr int kSteps[] = {8, 16, 32};

constexpr int kCoco[] = {0, 1, 2, 3, 5, 6, 7};     ///< Class numbers of the kinds, in the order of `Kinds`

/// Places in `Kinds`. A tram ("train") is as wide and as long as a bus.
struct Known { size_t at; ObjClass cls; };
constexpr Known kVehicles[] = {{2, ObjClass::CAR}, {6, ObjClass::TRUCK}, {4, ObjClass::BUS}, {5, ObjClass::BUS}};
constexpr Known kOthers[]   = {{3, ObjClass::MOTORCYCLE}, {1, ObjClass::BICYCLE}, {0, ObjClass::PERSON}};

/// Weak detections still help the tracker to hold on to a known road user, so
/// the limits are low; starting a new track takes more (see tracker.cpp).
constexpr float kLowestScore[] = {0.20f, 0.20f, 0.25f, 0.25f, 0.25f, 0.25f};

constexpr float kSameObject  = 0.50f;      ///< Overlap from which two boxes are one road user
constexpr float kSameEdges   = 0.75f;      ///< Overlap from which boxes are averaged
constexpr float kNearRim     = 0.2f;       ///< Share of its size that a road user has to keep from where a view is cut, to be measured in it
constexpr float kPartInside  = 0.8f;       ///< Share of a box inside a larger one, from which it is a part of that road user,
constexpr float kPartWide    = 0.6f;       ///< if it is also this wide, compared with the larger one

/// Kinds that can be mistaken for each other compete in one group.
int group(ObjClass c) {
    switch (c) {
        case ObjClass::PERSON:                               return 2;
        case ObjClass::MOTORCYCLE: case ObjClass::BICYCLE:   return 1;
        default:                                             return 0;
    }
}

float area(const Box& b) { return std::max(0.0f, b.width()) * std::max(0.0f, b.height()); }

float shared(const Box& a, const Box& b) {
    const float w = std::min(a.x1, b.x1) - std::max(a.x0, b.x0), h = std::min(a.y1, b.y1) - std::max(a.y0, b.y0);
    return w > 0 && h > 0 ? w * h : 0.0f;
}

/// One box lies inside the other and both end at the same line on the road: two
/// vehicles cannot stand on one spot. Often the larger one includes a bridge behind.
bool sameSpot(const Box& a, const Box& b) {
    const float across = std::min(a.x1, b.x1) - std::max(a.x0, b.x0);
    return across > 0.85f * std::min(a.width(), b.width()) && std::fabs(a.y1 - b.y1) < 0.1f * std::min(a.height(), b.height());
}

bool stronger(const Detection& a, const Detection& b) { return a.score > b.score; }

constexpr int kBins = static_cast<int>(std::tuple_size<decltype(Detection::facing)>::value);

/// Mean direction and size over the cells that see one road user.
class Facing {
public:
    void add(const Detection& d) {
        if (!(d.length > 0)) return;
        weight_ += d.score;
        for (size_t k = 0; k < facing_.size(); ++k) facing_[k] += d.score * d.facing[k];
        length_ += d.score * d.length;
        width_ += d.score * d.width;
        height_ += d.score * d.height;
    }
    void put(Detection& d) const {
        if (weight_ <= 0) return;
        for (size_t k = 0; k < facing_.size(); ++k) d.facing[k] = facing_[k] / weight_;
        d.length = length_ / weight_;
        d.width = width_ / weight_;
        d.height = height_ / weight_;
        direct(d);
    }
private:
    std::array<float, kBins> facing_{};
    float weight_ = 0, length_ = 0, width_ = 0, height_ = 0;
};

void takeFacing(Detection& to, const Detection& from) {
    to.facing = from.facing;
    to.heading = from.heading;
    to.heading_sigma = from.heading_sigma;
    to.length = from.length;
    to.width = from.width;
    to.height = from.height;
}

} // namespace

void direct(Detection& d) {
    constexpr float kAt = 6.28318531f / kBins;
    // The training wants every answer 1 / sqrt(12) rad wide; that width says nothing about the error.
    constexpr float kTaught = 1.0f / 12, kLeast = 0.06f;
    constexpr float kLikely = 0.75f;       // share of the answer below which there is none; it covers five eighths of all directions
    const int best = static_cast<int>(std::max_element(d.facing.begin(), d.facing.end()) - d.facing.begin());
    float share = 0, first = 0, second = 0;
    for (int off = -2; off <= 2; ++off) {
        // Front and rear look alike: both together tell how the vehicle stands, the shares which way round.
        const float p = d.facing[static_cast<size_t>((best + off + kBins) % kBins)] + d.facing[static_cast<size_t>((best + off + kBins + kBins / 2) % kBins)];
        share += p;
        first += p * static_cast<float>(off);
        second += p * static_cast<float>(off * off);
    }
    d.heading = 0;
    d.heading_sigma = kInf;
    if (!(share > kLikely)) return;
    const float mean = first / share, spread = (second / share - mean * mean) * kAt * kAt;
    d.heading = std::remainder((static_cast<float>(best) + mean) * kAt, 6.28318531f);
    d.heading_sigma = std::sqrt(std::max(kLeast * kLeast, spread - kTaught));
}

bool judge(float object, const Kinds& kinds, Detection& d) {
    float best = 0, none = 1;              // probability that it is no kind of vehicle
    for (const Known& k : kVehicles) {
        const float s = kinds[k.at];
        none *= 1.0f - s;
        if (s > best) { best = s; d.cls = k.cls; }
    }
    best = 1.0f - none;                    // "car or truck, cannot tell" is still surely a vehicle
    for (const Known& k : kOthers) if (kinds[k.at] > best) { best = kinds[k.at]; d.cls = k.cls; }
    d.score = best * object;
    return d.score >= kLowestScore[static_cast<size_t>(d.cls)];
}

int cells(int width, int height) {
    int n = 0;
    for (int s : kSteps) n += (width / s) * (height / s);
    return n;
}

Part wholeView(int picture_width, int picture_height, int width, int height, float horizon) {
    const int band = static_cast<int>(static_cast<int64_t>(picture_width) * height / width);
    if (band >= picture_height) return {0, 0, picture_width, picture_height};
    const int top = static_cast<int>(horizon) - band / 2;
    return {0, std::clamp(top, 0, picture_height - band), picture_width, band};
}

Part enlargedView(const Box& wanted, int picture_width, int picture_height, int width, int height) {
    const float w = static_cast<float>(picture_width), h = static_cast<float>(picture_height);
    const float shape = static_cast<float>(width) / static_cast<float>(height);
    float pw = std::max(wanted.width(), 32.0f), ph = std::max(wanted.height(), 32.0f);
    if (pw < ph * shape) pw = ph * shape; else ph = pw / shape;
    pw = std::min(pw, w);
    ph = std::min(ph, h);
    const float x = std::clamp((wanted.x0 + wanted.x1 - pw) / 2, 0.0f, w - pw);
    const float y = std::clamp((wanted.y0 + wanted.y1 - ph) / 2, 0.0f, h - ph);
    return {static_cast<int>(x), static_cast<int>(y), static_cast<int>(pw), static_cast<int>(ph)};
}

float overlap(const Box& a, const Box& b) {
    const float s = shared(a, b), joint = area(a) + area(b) - s;
    return joint > 0 ? s / joint : 0.0f;
}

void decode(const float* p, int width, int height, const Look& look, std::vector<Detection>& found) {
    // Edges count from the picture's corner, pixels from the middle of the first one.
    const float left = static_cast<float>(look.part.x) - 0.5f, top = static_cast<float>(look.part.y) - 0.5f;
    for (int step : kSteps) {
        const int columns = width / step, rows = height / step;
        for (int row = 0; row < rows; ++row) for (int column = 0; column < columns; ++column, p += kValues) {
            if (!(p[4] >= kAnyObject)) continue;
            Kinds kinds;
            for (size_t k = 0; k < kinds.size(); ++k) kinds[k] = p[5 + kCoco[k]];
            Detection d;
            if (!judge(p[4], kinds, d)) continue;

            const float unit = static_cast<float>(step) * look.step;
            const float x = (p[0] + static_cast<float>(column)) * unit, y = (p[1] + static_cast<float>(row)) * unit;
            const float w = std::exp(p[2]) * unit, h = std::exp(p[3]) * unit;
            d.box = {left + x - w / 2, top + y - h / 2, left + x + w / 2, top + y + h / 2};
            d.from_crop = look.crop;
            if (std::isfinite(x) && std::isfinite(y) && std::isfinite(w) && std::isfinite(h) && w > 1 && h > 1) found.push_back(d);
        }
    }
}

void suppress(std::vector<Detection>& found) {
    std::sort(found.begin(), found.end(), stronger);
    size_t kept = 0;
    for (size_t i = 0; i < found.size(); ++i) {
        Detection d = found[i];
        if (d.score <= 0) continue;
        float sum = d.score;
        Facing facing;
        facing.add(d);
        Box   mean{d.box.x0 * sum, d.box.y0 * sum, d.box.x1 * sum, d.box.y1 * sum};
        for (size_t j = i + 1; j < found.size(); ++j) {
            Detection& o = found[j];
            if (o.score <= 0 || group(o.cls) != group(d.cls)) continue;
            const float same = overlap(o.box, d.box);
            if (same < kSameObject) continue;
            if (same > kSameEdges) {
                mean.x0 += o.box.x0 * o.score; mean.y0 += o.box.y0 * o.score;
                mean.x1 += o.box.x1 * o.score; mean.y1 += o.box.y1 * o.score;
                sum += o.score;
                facing.add(o);
            }
            o.score = 0;
        }
        d.box = {mean.x0 / sum, mean.y0 / sum, mean.x1 / sum, mean.y1 / sum};
        facing.put(d);
        found[kept++] = d;
    }
    found.resize(kept);
}

Box reliablePart(const Part& part, float step, int picture_width, int picture_height) {
    const float rim = 3 * step;            // the network places cut edges about this far inside
    return {part.x > 0 ? static_cast<float>(part.x) + rim : -kInf, part.y > 0 ? static_cast<float>(part.y) + rim : -kInf,
            part.x + part.width < picture_width ? static_cast<float>(part.x + part.width) - rim : kInf,
            part.y + part.height < picture_height ? static_cast<float>(part.y + part.height) - rim : kInf};
}

/// The enlarged view cannot measure it: it ends outside, or so close to where that view is cut that the
/// network places the end wrongly. A car 4 m ahead would seem to stand on the road one metre further away.
static bool tooNear(const Box& b, const Box& inside) {
    const float across = kNearRim * b.width(), along = kNearRim * b.height();
    return b.x0 < inside.x0 + across || b.x1 > inside.x1 - across || b.y0 < inside.y0 + along || b.y1 > inside.y1 - along;
}

void merge(std::vector<Detection>& whole, const std::vector<Detection>& crop, const Part& part, float step,
           int picture_width, int picture_height) {
    const Box inside = reliablePart(part, step, picture_width, picture_height);
    const size_t first = whole.size();
    for (const Detection& c : crop) {
        if (c.box.x0 < inside.x0 || c.box.y0 < inside.y0 || c.box.x1 > inside.x1 || c.box.y1 > inside.y1) continue;
        Detection* same = nullptr;
        float most = kSameObject;
        bool  part_of = false;
        for (size_t i = 0; i < first; ++i) {
            Detection& w = whole[i];
            if (w.from_crop || group(w.cls) != group(c.cls)) continue;
            const float o = overlap(w.box, c.box);
            const bool  near = tooNear(w.box, inside);
            part_of = part_of || (near && shared(w.box, c.box) > kPartInside * area(c.box) &&
                                  (o >= kSameObject || c.box.width() > kPartWide * w.box.width()));
            if (o >= most && !near) { most = o; same = &w; }
        }
        if (part_of) continue;             // near road users are large enough in the whole picture
        if (!same) { whole.push_back(c); continue; }
        // The kind is taken from the more certain look, the box from the sharper one.
        const Detection w = *same;
        *same = c;
        same->score = std::max(w.score, c.score);
        if (w.score > c.score) same->cls = w.cls;
        if (w.heading_sigma < c.heading_sigma) takeFacing(*same, w);
    }
}

void finish(std::vector<Detection>& found, const Part& part, int picture_width, int picture_height) {
    const float w = static_cast<float>(picture_width), h = static_cast<float>(picture_height);
    for (size_t i = 0; i < found.size(); ++i) for (size_t j = 0; j < found.size(); ++j) {
        Detection &a = found[i], &b = found[j];
        if (i != j && group(a.cls) == 0 && group(b.cls) == 0 && b.score > 0 && a.score >= b.score && sameSpot(a.box, b.box)) b.score = 0;
    }
    for (Detection& bike : found) {
        if (group(bike.cls) != 1) continue;
        for (Detection& rider : found) {
            if (rider.cls != ObjClass::PERSON || rider.score <= 0) continue;
            const float apart = std::fabs(rider.box.x0 + rider.box.x1 - bike.box.x0 - bike.box.x1) / 2;
            const bool  on_it = apart < 0.5f * std::max(rider.box.width(), 0.6f * bike.box.width()) &&
                                rider.box.y0 < bike.box.y0 + 0.2f * bike.box.height() &&
                                rider.box.y1 > bike.box.y0 && rider.box.y1 < bike.box.y1 + 0.15f * bike.box.height();
            if (!on_it) continue;
            bike.box = {std::min(bike.box.x0, rider.box.x0), std::min(bike.box.y0, rider.box.y0),
                        std::max(bike.box.x1, rider.box.x1), std::max(bike.box.y1, rider.box.y1)};
            bike.score = std::max(bike.score, rider.score);
            if (rider.heading_sigma < bike.heading_sigma) takeFacing(bike, rider);
            rider.score = 0;
        }
    }
    const float rim = 0.006f * std::max(w, h);
    const float x0 = static_cast<float>(part.x) + rim, x1 = static_cast<float>(part.x + part.width - 1) - rim;
    const float y0 = static_cast<float>(part.y) + rim, y1 = static_cast<float>(part.y + part.height - 1) - rim;
    const float low = std::min(h, static_cast<float>(part.y + part.height)) - 0.07f * h;
    for (Detection& d : found) {
        d.truncated = d.box.x0 < x0 || d.box.y0 < y0 || d.box.x1 > x1 || d.box.y1 > y1;
        d.box = {std::clamp(d.box.x0, -0.5f, w - 0.5f), std::clamp(d.box.y0, -0.5f, h - 0.5f),
                 std::clamp(d.box.x1, -0.5f, w - 0.5f), std::clamp(d.box.y1, -0.5f, h - 0.5f)};
        // Our own car: bonnet and dashboard are wide, at the lower edge of what was looked at and do not
        // reach up to where a real vehicle this close would. Or the whole view is "a car".
        const bool own = d.box.y1 > low && ((d.box.width() > 0.4f * w && d.box.y0 > 0.56f * h) || d.box.width() > 0.9f * w);
        if (own || d.box.width() < 2 || d.box.height() < 2) d.score = 0;
    }
    found.erase(std::remove_if(found.begin(), found.end(), [](const Detection& d) { return d.score <= 0; }), found.end());
    std::sort(found.begin(), found.end(), stronger);
}

} // namespace miles::yolox
