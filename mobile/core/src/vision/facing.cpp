#include "facing.hpp"
#include "users.hpp"
#include "yolox.hpp"
#include <algorithm>
#include <cmath>

namespace miles::facing {
namespace {

constexpr float kRoom  = 1.15f;            ///< Side of the square / longer side of the box, as in the training
constexpr float kPersonHeight = 60.0f / 960;   ///< Least height of a person / width of the picture
constexpr float kClearShare   = 0.8f;      ///< What the best direction and two on each side must hold together
constexpr float kLeast = 10.0f;            ///< Height below which nobody can tell front from rear [px]
constexpr float kLampSpot = 0.002f;        ///< Share of the box that a lamp fills at least, with its glare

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

bool againstLamps(const Image& image, const Detection& d) {
    if (d.cls != ObjClass::CAR && d.cls != ObjClass::TRUCK && d.cls != ObjClass::BUS) return false;
    const float ahead = std::isfinite(d.heading_sigma) ? std::cos(d.heading) : 0;
    if (!(std::fabs(ahead) > 0.5f)) return false;              // seen from the side
    const auto pixel = [](float at, int size) { return static_cast<int>(std::lround(std::clamp(at, 0.0f, static_cast<float>(size)))); };
    const Box& b = d.box;
    if (!std::isfinite(b.x0 + b.y0 + b.x1 + b.y1) || image.rgb.size() < static_cast<size_t>(image.width()) * static_cast<size_t>(image.height()) * 3) return false;
    // Lamps sit neither in the windows nor at the wheels, and the number plate in the middle is white too.
    const int x0 = pixel(b.x0, image.width()), x1 = pixel(b.x1, image.width()), side = static_cast<int>(std::lround(0.36f * static_cast<float>(x1 - x0)));
    const int y0 = pixel(b.y0 + 0.3f * b.height(), image.height()), y1 = pixel(b.y0 + 0.9f * b.height(), image.height());
    int white[2] = {}, red[2] = {};
    for (int y = y0; y < y1; ++y) for (int x = x0; x < x1; ++x) {
        if (x >= x0 + side && x < x1 - side) continue;
        const uint8_t* p = &image.rgb[(static_cast<size_t>(y) * static_cast<size_t>(image.width()) + static_cast<size_t>(x)) * 3];
        const int r = p[0], g = p[1], blue = p[2], most = std::max({r, g, blue}), at = x < x0 + side ? 0 : 1;
        white[at] += std::min({r, g, blue}) >= 200 || (most >= 250 && 4 * blue >= 3 * r);
        red[at] += most >= 110 && 20 * (r - g) > 7 * most;
    }
    const float least = kLampSpot * b.width() * b.height();
    const auto both = [least](const int* n) { return static_cast<float>(std::min(n[0], n[1])) >= std::max(1.0f, least); };
    const int whites = white[0] + white[1], reds = red[0] + red[1];
    return ahead > 0 ? both(white) && whites > reds : both(red) && reds > 2 * whites;
}

void doubt(Detection& d, bool closer, bool dark, int picture_width) {
    const bool person = d.cls == ObjClass::PERSON;
    if (!person && d.cls != ObjClass::BICYCLE && d.cls != ObjClass::MOTORCYCLE && (closer || !dark)) return;
    const int n = static_cast<int>(d.facing.size()), best = static_cast<int>(std::max_element(d.facing.begin(), d.facing.end()) - d.facing.begin());
    float share = 0;
    for (int off = -2; off <= 2; ++off) share += d.facing[static_cast<size_t>((best + off + n) % n)];
    if (closer && share >= kClearShare && (!person || d.box.height() >= kPersonHeight * static_cast<float>(picture_width))) return;
    d.facing = {};
    d.heading = 0;
    d.heading_sigma = kInf;
}

} // namespace miles::facing
