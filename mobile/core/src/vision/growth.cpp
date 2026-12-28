#include "growth.hpp"
#include <algorithm>
#include <array>
#include <cmath>

namespace miles {
namespace {

constexpr float kLeastSide = 8;            ///< Boxes smaller than this show nothing [px]
constexpr float kInner     = 0.45f;        ///< Of the box, to each side of its middle: the rest is mostly background
constexpr float kSmallest  = 0.88f, kLargest = 2.3f;             ///< Growth tried
constexpr float kStep      = 1.04f;        ///< from one to the next
constexpr float kNone      = 0.4f;         ///< Up to this share of the claimed growth it hardly grew,
constexpr float kReal      = 0.7f, kTooFast = 1.8f;              ///< and from here to there as claimed, or even more
constexpr float kHardly    = 1.10f;        ///< Whatever is claimed: what grew by more did not "hardly grow",
constexpr float kClearly   = 1.20f;        ///< and from here on it certainly came nearer. Between them nobody can tell
constexpr float kAside     = 0.40f;        ///< Search to each side, share of the size of the box
constexpr float kRoughSamples = 14;        ///< Across the box at first
constexpr size_t kTries    = 2;            ///< The best ones are looked at finely
constexpr int   kFiner     = 3;            ///< Times half the way
constexpr float kDark      = 12;           ///< Brightness that is hardly more than noise: below that the scale is linear
constexpr float kPlain     = 4;            ///< Variance below which there is nothing to see
constexpr float kWhole     = 0.9f;         ///< So much of a vehicle must be in the picture
constexpr int   kFewest    = 30;           ///< Samples

std::array<uint8_t, 256> logarithmic() {
    std::array<uint8_t, 256> to{};
    for (size_t i = 0; i < to.size(); ++i) to[i] = static_cast<uint8_t>(255 * std::log(1 + static_cast<float>(i) / kDark) / std::log(1 + 255 / kDark));
    return to;
}

/// Mean of `n` by `n` samples each.
Patch coarser(const Patch& p, int n) {
    if (n < 2) return p;
    Patch out;
    out.t = p.t;
    out.box = p.box;
    out.width = p.width / n;
    out.height = p.height / n;
    out.step = p.step * static_cast<float>(n);
    out.x0 = p.x0 + p.step * static_cast<float>(n - 1) / 2;
    out.y0 = p.y0 + p.step * static_cast<float>(n - 1) / 2;
    out.light.resize(static_cast<size_t>(out.width) * static_cast<size_t>(out.height));
    for (int y = 0; y < out.height; ++y) for (int x = 0; x < out.width; ++x) {
        int sum = 0;
        for (int b = 0; b < n; ++b) for (int a = 0; a < n; ++a) sum += p.light[static_cast<size_t>((y * n + b) * p.width + x * n + a)];
        out.light[static_cast<size_t>(y * out.width + x)] = static_cast<uint8_t>(sum / (n * n));
    }
    return out;
}

/// The earlier picture laid over the present one.
class Overlay {
public:
    Overlay(const Patch& before, const Patch& now) : now_(now) {
        const float cx = (before.box.x0 + before.box.x1) / 2, cy = (before.box.y0 + before.box.y1) / 2;
        const float rx = kInner * before.box.width(), ry = kInner * before.box.height();
        for (int y = 0; y < before.height; ++y) for (int x = 0; x < before.width; ++x) {
            const float dx = before.x0 + static_cast<float>(x) * before.step - cx, dy = before.y0 + static_cast<float>(y) * before.step - cy;
            if (std::fabs(dx) <= rx && std::fabs(dy) <= ry) samples_.push_back({dx, dy, static_cast<float>(before.light[static_cast<size_t>(y * before.width + x)])});
        }
    }

    /// How much of the earlier picture would then still lie on the present one.
    float covered(float times, float x, float y) const {
        const float ox = (x - now_.x0) / now_.step, oy = (y - now_.y0) / now_.step, scale = times / now_.step;
        size_t in = 0;
        for (const Sample& s : samples_) {
            const float u = ox + s.dx * scale, v = oy + s.dy * scale;
            in += u >= 0 && v >= 0 && u < static_cast<float>(now_.width - 1) && v < static_cast<float>(now_.height - 1);
        }
        return samples_.empty() ? 0 : static_cast<float>(in) / static_cast<float>(samples_.size());
    }

    /// Correlation if the middle of the earlier box lies at the camera pixel (x, y) now, and all is `times` as large.
    float at(float times, float x, float y) const {
        const float ox = (x - now_.x0) / now_.step, oy = (y - now_.y0) / now_.step, scale = times / now_.step;
        const float w = static_cast<float>(now_.width - 1), h = static_cast<float>(now_.height - 1);
        float a = 0, aa = 0, b = 0, bb = 0, ab = 0;
        int n = 0;
        for (const Sample& s : samples_) {
            const float u = ox + s.dx * scale, v = oy + s.dy * scale;
            if (!(u >= 0 && v >= 0 && u < w && v < h)) continue;
            const int iu = static_cast<int>(u), iv = static_cast<int>(v);
            const float fu = u - static_cast<float>(iu), fv = v - static_cast<float>(iv);
            const uint8_t* const p = &now_.light[static_cast<size_t>(iv * now_.width + iu)];
            const float g = (1 - fv) * ((1 - fu) * p[0] + fu * p[1]) + fv * ((1 - fu) * p[now_.width] + fu * p[now_.width + 1]);
            a += s.value; aa += s.value * s.value;
            b += g;       bb += g * g;
            ab += s.value * g;
            ++n;
        }
        // Much of it outside of the cut-out: what is left may fit by chance.
        if (n < kFewest || n < static_cast<int>(samples_.size()) * 7 / 10) return 0;
        const float k = static_cast<float>(n), va = aa - a * a / k, vb = bb - b * b / k;
        return va > kPlain * k && vb > kPlain * k ? (ab - a * b / k) / std::sqrt(va * vb) : 0;
    }

private:
    struct Sample { float dx, dy, value; };
    const Patch& now_;
    std::vector<Sample> samples_;
};

} // namespace

Patch cutOut(const Image& image, const Box& box, float margin, int finest) {
    Patch p;
    const float w = static_cast<float>(image.width()), h = static_cast<float>(image.height());
    if (!(box.width() >= kLeastSide && box.height() >= kLeastSide) || !(box.x0 > -w && box.x1 < 2 * w && box.y0 > -h && box.y1 < 2 * h) ||
        image.gray.size() < static_cast<size_t>(image.width()) * static_cast<size_t>(image.height())) return p;
    static const std::array<uint8_t, 256> scale = logarithmic();
    p.t = image.t;
    p.box = box;
    const int step = std::max(1, static_cast<int>(std::ceil(std::max(box.width(), box.height()) / static_cast<float>(finest))));
    const int x0 = std::max(0, static_cast<int>(box.x0 - margin * box.width())), x1 = std::min(image.width(), static_cast<int>(box.x1 + margin * box.width()) + 1);
    const int y0 = std::max(0, static_cast<int>(box.y0 - margin * box.height())), y1 = std::min(image.height(), static_cast<int>(box.y1 + margin * box.height()) + 1);
    p.width = (x1 - x0) / step;
    p.height = (y1 - y0) / step;
    if (p.width < 4 || p.height < 4) return Patch();
    p.step = static_cast<float>(step);
    p.x0 = static_cast<float>(x0) + (p.step - 1) / 2;
    p.y0 = static_cast<float>(y0) + (p.step - 1) / 2;
    p.light.resize(static_cast<size_t>(p.width) * static_cast<size_t>(p.height));
    for (int y = 0; y < p.height; ++y) for (int x = 0; x < p.width; ++x) {
        int sum = 0;
        for (int b = 0; b < step; ++b) {
            const uint8_t* const row = &image.gray[static_cast<size_t>(y0 + y * step + b) * static_cast<size_t>(image.width()) + static_cast<size_t>(x0 + x * step)];
            for (int a = 0; a < step; ++a) sum += row[a];
        }
        p.light[static_cast<size_t>(y * p.width + x)] = scale[static_cast<size_t>(sum / (step * step))];
    }
    return p;
}

Growth growth(const Patch& before, const Patch& now, float times) {
    Growth g;
    if (before.empty() || now.empty() || !(times > 1)) return g;
    const int less = std::max(1, static_cast<int>(std::lround(static_cast<float>(std::max(before.width, before.height)) / kRoughSamples)));
    const Patch rough_before = coarser(before, less), rough_now = coarser(now, std::max(1, static_cast<int>(std::lround(static_cast<float>(less) * before.step / now.step))));
    const Overlay rough(rough_before, rough_now), fine(before, now);
    const float cx = (now.box.x0 + now.box.x1) / 2, cy = (now.box.y0 + now.box.y1) / 2;
    // At the edge of the camera picture most of it may be outside. Then nobody can tell whether it grew.
    if (fine.covered(std::min(times, kLargest), cx, cy) < kWhole) return g;
    const float reach_x = kAside * before.box.width(), reach_y = kAside * before.box.height();

    // First roughly, everywhere; then finely around the best places.
    struct Fit { float match, times, x, y; };
    const auto best = [&](float from, float to) {
        std::vector<Fit> fits;
        for (float s = from; s <= to; s *= kStep) {
            Fit f{0, s, cx, cy};
            for (float dy = -reach_y; dy <= reach_y; dy += rough_before.step) for (float dx = -reach_x; dx <= reach_x; dx += rough_before.step) {
                const float m = rough.at(s, cx + dx, cy + dy);
                if (m > f.match) f = {m, s, cx + dx, cy + dy};
            }
            fits.push_back(f);
        }
        std::sort(fits.begin(), fits.end(), [](const Fit& a, const Fit& b) { return a.match > b.match; });
        float most = 0;
        for (size_t i = 0; i < std::min(kTries, fits.size()); ++i) {
            Fit f = fits[i];
            f.match = 0;
            float move = rough_before.step;
            for (int k = 0; k < kFiner; ++k) {
                const Fit from_here = f;
                move /= 2;
                for (int b = -1; b <= 1; ++b) for (int a = -1; a <= 1; ++a) {
                    const float x = from_here.x + static_cast<float>(a) * move, y = from_here.y + static_cast<float>(b) * move, m = fine.at(f.times, x, y);
                    if (m > f.match) f = {m, f.times, x, y};
                }
            }
            most = std::max(most, f.match);
        }
        return most;
    };
    const float more = std::min(times, kLargest) - 1;
    g.same = best(kSmallest, std::min(1 + kNone * more, kHardly));
    g.claimed = best(std::min(1 + kReal * more, kClearly), std::min(kLargest, 1 + kTooFast * more));
    return g;
}

} // namespace miles
