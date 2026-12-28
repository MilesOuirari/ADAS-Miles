#include "letterbox.hpp"
#include <algorithm>
#include <cmath>
#include <numeric>

namespace miles {
namespace {
constexpr float kGrey = 114.0f;            // the padding YOLOX was trained with

bool holds(const Image& image, const Part& p) {
    return p.x >= 0 && p.y >= 0 && p.width >= 2 && p.height >= 2 && p.x + p.width <= image.width() && p.y + p.height <= image.height() &&
           image.rgb.size() >= static_cast<size_t>(image.width()) * static_cast<size_t>(image.height()) * 3;
}

/// Calls `see(r + g + b)` for a sparse grid, which is enough.
template <class See> void upperHalf(const Image& image, const Part& part, See see) {
    if (!holds(image, part)) return;
    for (int y = part.y; y < part.y + (part.height + 1) / 2; y += 8) for (int x = part.x; x < part.x + part.width; x += 8) {
        const uint8_t* p = &image.rgb[(static_cast<size_t>(y) * static_cast<size_t>(image.width()) + static_cast<size_t>(x)) * 3];
        see(static_cast<uint32_t>(p[0]) + p[1] + p[2]);
    }
}

} // namespace

float brightness(const Image& image, const Part& part) {
    uint32_t sum = 0, count = 0;
    upperHalf(image, part, [&](uint32_t grey) { sum += grey; count += 3; });
    return count ? static_cast<float>(sum) / static_cast<float>(count) : 0;
}

float skylight(const Image& image, const Part& part) {
    std::array<uint32_t, 256> darker{};    // how many samples have each brightness, then: at most
    upperHalf(image, part, [&](uint32_t grey) { ++darker[grey / 3]; });
    std::partial_sum(darker.begin(), darker.end(), darker.begin());
    if (darker.back() == 0) return 0;
    return static_cast<float>(std::lower_bound(darker.begin(), darker.end(), darker.back() - darker.back() / 5) - darker.begin());
}

float nightGamma(float brightness) {
    constexpr float kNight = 45, kDay = 70, kStrongest = 0.6f;       // none of our recordings by day was ever below the first one
    return kStrongest + (1 - kStrongest) * std::clamp((brightness - kNight) / (kDay - kNight), 0.0f, 1.0f);
}

bool Night::at(Time t, float skylight) {
    constexpr float kDark = 70, kBright = 85;
    constexpr float kEnough = 100;         // brightness above kBright, times seconds. Street lamps in fog came to 40.
    if (t < before_) *this = Night();      // another recording
    light_ = skylight < kBright ? 0 : light_ + (skylight - kBright) * static_cast<float>(t - before_);
    before_ = t;
    if (skylight < kDark) night_ = true;
    else if (light_ >= kEnough) night_ = false;
    return night_;
}

void Letterbox::Filter::build(int in, int out, float step) {
    const float reach = std::max(1.0f, step);
    taps = std::min(in, static_cast<int>(std::ceil(2 * reach)) + 1);
    begin.resize(static_cast<size_t>(out));
    weight.resize(static_cast<size_t>(out) * static_cast<size_t>(taps));
    exact.resize(static_cast<size_t>(taps));
    for (int i = 0; i < out; ++i) {
        const float middle = (static_cast<float>(i) + 0.5f) * step - 0.5f;
        const int   first  = std::clamp(static_cast<int>(std::ceil(middle - reach)), 0, in - taps);
        float sum = 0;
        for (int k = 0; k < taps; ++k) {
            const float w = std::max(0.0f, 1.0f - std::fabs(static_cast<float>(first + k) - middle) / reach);
            exact[static_cast<size_t>(k)] = w;
            sum += w;
        }
        // Whole numbers that add up to exactly 256: the rounding error is carried along.
        uint16_t* q = weight.data() + static_cast<size_t>(i) * static_cast<size_t>(taps);
        float run = 0;
        int   done = 0;
        for (int k = 0; k < taps; ++k) {
            run += exact[static_cast<size_t>(k)] / sum * 256.0f;
            const int upto = k + 1 == taps ? 256 : static_cast<int>(std::lround(run));
            q[k] = static_cast<uint16_t>(upto - done);
            done = upto;
        }
        begin[static_cast<size_t>(i)] = first;
    }
}

float Letterbox::fill(const Image& image, const Part& part, int width, int height, float gamma, float* tensor) {
    if (!holds(image, part) || width < 1 || height < 1 || !(gamma > 0)) return 0;
    if (gamma != tone_gamma_) {
        for (size_t v = 0; v < tone_.size(); ++v) tone_[v] = 255 * std::pow(static_cast<float>(v) / 255, gamma);
        tone_gamma_ = gamma;
    }

    const float step = std::max(static_cast<float>(part.width) / static_cast<float>(width),
                                static_cast<float>(part.height) / static_cast<float>(height));
    const int ow = std::clamp(static_cast<int>(std::lround(static_cast<float>(part.width) / step)), 1, width);
    const int oh = std::clamp(static_cast<int>(std::lround(static_cast<float>(part.height) / step)), 1, height);
    across_.build(part.width, ow, step);
    down_.build(part.height, oh, step);

    const size_t samples = static_cast<size_t>(part.width) * 3;
    row_.resize(samples);
    for (int y = 0; y < oh; ++y) {
        // Down first: this touches every input byte and is a loop the compiler vectorises.
        uint16_t* const acc = row_.data();
        std::fill(row_.begin(), row_.end(), static_cast<uint16_t>(0));
        for (int k = 0; k < down_.taps; ++k) {
            const uint16_t w = down_.weight[static_cast<size_t>(y * down_.taps + k)];
            if (w == 0) continue;
            const size_t from = static_cast<size_t>(part.y + down_.begin[static_cast<size_t>(y)] + k);
            const uint8_t* const in = image.rgb.data() +
                (from * static_cast<size_t>(image.width()) + static_cast<size_t>(part.x)) * 3;
            for (size_t i = 0; i < samples; ++i) acc[i] = static_cast<uint16_t>(acc[i] + w * in[i]);
        }
        float* const line = tensor + static_cast<size_t>(y) * static_cast<size_t>(width) * 3;
        float* out = line;
        const uint16_t* w = across_.weight.data();
        for (int x = 0; x < ow; ++x, w += across_.taps, out += 3) {
            const uint16_t* in = acc + across_.begin[static_cast<size_t>(x)] * 3;
            uint32_t sr = 0, sg = 0, sb = 0;
            for (int k = 0; k < across_.taps; ++k, in += 3) {
                const uint32_t f = w[k];
                sr += f * in[0];
                sg += f * in[1];
                sb += f * in[2];
            }
            constexpr float unit = 1.0f / 65536.0f;
            out[0] = static_cast<float>(sb) * unit;
            out[1] = static_cast<float>(sg) * unit;
            out[2] = static_cast<float>(sr) * unit;
        }
        if (gamma != 1) for (float* v = line; v < out; ++v) *v = tone_[static_cast<size_t>(*v + 0.5f)];
        std::fill(out, line + width * 3, kGrey);
    }
    const size_t row = static_cast<size_t>(width) * 3;
    std::fill(tensor + static_cast<size_t>(oh) * row, tensor + static_cast<size_t>(height) * row, kGrey);
    return step;
}

} // namespace miles
