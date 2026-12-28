#include "facing.hpp"
#include "users.hpp"
#include "yolox.hpp"
#include <algorithm>
#include <cmath>
#include <tuple>

namespace miles::facing {
namespace {

constexpr float kRoom  = 1.15f;            ///< Side of the square / longer side of the box, as in the training
constexpr float kPersonHeight = 60.0f / 960;   ///< Least height of a person / width of the picture
constexpr float kClearShare   = 0.8f;      ///< What the best direction and two on each side must hold together
constexpr float kLeast = 10.0f;            ///< Height below which a closer look shows nothing [px]
constexpr float kFrontHeight = 50.0f;     ///< Height below which nobody can tell front from rear [px]

} // namespace

Part around(const Box& box, int w, int h) {
    const float side = kRoom * std::max(box.width(), box.height());
    // Edges of boxes count from the corner of the picture, half a pixel before the middle of its first pixel.
    const float x = (box.x0 + box.x1) / 2 + 0.5f, y = (box.y0 + box.y1) / 2 + 0.5f;
    if (!(side >= 2) || !std::isfinite(x + y + side)) return {};
    const auto edge = [](float at, int most) { return static_cast<int>(std::lround(std::clamp(at, 0.0f, static_cast<float>(most)))); };
    const int x0 = edge(x - side / 2, w), x1 = edge(x + side / 2, w), y0 = edge(y - side / 2, h), y1 = edge(y + side / 2, h);
    return {x0, y0, x1 - x0, y1 - y0};
}

std::vector<size_t> choose(const std::vector<Detection>& found, int most, unsigned round) {
    std::vector<size_t> all;
    for (size_t i = 0; i < found.size(); ++i) if (found[i].box.height() >= kLeast) all.push_back(i);
    if (most < 1) return {};
    const size_t n = static_cast<size_t>(most);
    if (all.size() <= n) return all;
    // Large in the picture = close to us.
    const auto size = [&](size_t i) { return std::max(found[i].box.width(), found[i].box.height()); };
    std::sort(all.begin(), all.end(), [&](size_t a, size_t b) { return size(a) > size(b); });
    const size_t always = (n + 1) / 2, rest = all.size() - always;
    std::vector<size_t> out(all.begin(), all.begin() + static_cast<std::ptrdiff_t>(always));
    for (size_t k = 0; k < n - always; ++k) out.push_back(all[always + (round * (n - always) + k) % rest]);
    return out;
}

void take(const float* raw, Detection& d) {
    Detection seen;
    users::face(raw, seen);
    if (!(seen.facing[0] + seen.facing[8] >= 0) || seen.length <= 0) return;
    d.facing = seen.facing;
    yolox::direct(d);
    if (d.truncated && d.length > 0) return;               // half a car does not show how long it is
    d.length = seen.length;
    d.width  = seen.width;
    d.height = seen.height;
}

void doubt(Detection& d, bool closer, bool dark, int picture_width) {
    constexpr size_t n = std::tuple_size<decltype(d.facing)>::value;
    const bool person = d.cls == ObjClass::PERSON;
    d.dark = dark;
    if (person || d.cls == ObjClass::BICYCLE || d.cls == ObjClass::MOTORCYCLE) {
        const size_t best = static_cast<size_t>(std::max_element(d.facing.begin(), d.facing.end()) - d.facing.begin());
        float share = 0;
        for (size_t off = 0; off < 5; ++off) share += d.facing[(best + n - 2 + off) % n];
        if (closer && !dark && share >= kClearShare && (!person || d.box.height() >= kPersonHeight * static_cast<float>(picture_width))) return;
        d.facing = {};
        d.heading = 0;
        d.heading_sigma = kInf;
        return;
    }
    if (closer && !dark && d.box.height() >= kFrontHeight) return;
    for (size_t k = 0; k < n / 2; ++k) d.facing[k] = d.facing[k + n / 2] = (d.facing[k] + d.facing[k + n / 2]) / 2;
}

} // namespace miles::facing
