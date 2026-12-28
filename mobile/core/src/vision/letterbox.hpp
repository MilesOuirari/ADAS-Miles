#ifndef MILES_VISION_LETTERBOX_HPP
#define MILES_VISION_LETTERBOX_HPP

#include "miles/types.hpp"
#include <array>

namespace miles {

/// Part of a picture in whole pixels.
struct Part { int x = 0, y = 0, width = 0, height = 0; };

/// Mean brightness 0..255 of the upper half of a part: road ahead and sky, not the bonnet.
float brightness(const Image& image, const Part& part);

/// Exponent that brightens pictures of the night. The networks learned from daylight
/// pictures and find more of the dark cars this way; 1 = leave as it is.
float nightGamma(float brightness);

/// Whether it is night. Headlights and lamps make single pictures of the night as bright as a dull day, just when the
/// other car is close: after a really dark picture it stays night for a while.
class Night {
public:
    bool at(Time t, float brightness);
private:
    Time seen_ = -1e18;                    ///< Last really dark picture
};

/**
 * Fits a part of a picture into the input of a network: resized without
 * distortion, top left, the rest grey. Reuses its memory from call to call.
 */
class Letterbox {
public:
    /// `tensor` holds width x height pixels of three values 0..255 in the order B, G, R.
    /// Values become 255 (v / 255)^gamma. Returns picture pixels per network pixel,
    /// 0 if there is nothing to copy.
    float fill(const Image& image, const Part& part, int width, int height, float gamma, float* tensor);

private:
    /// Which input samples make up every output sample. A triangle filter: plain
    /// interpolation when enlarging, a weighted mean when reducing, so that thin
    /// structures of far cars do not fall between the samples.
    struct Filter {
        int taps = 0;
        std::vector<int>      begin;
        std::vector<uint16_t> weight;      ///< taps per output sample, sum 256
        std::vector<float>    exact;       ///< One output sample while it is worked out
        void build(int in, int out, float step);
    };
    Filter across_, down_;
    std::vector<uint16_t> row_;            ///< One output row at full input width
    std::array<float, 256> tone_{};        ///< What every brightness becomes, for tone_gamma_
    float tone_gamma_ = 0;
};

} // namespace miles

#endif
