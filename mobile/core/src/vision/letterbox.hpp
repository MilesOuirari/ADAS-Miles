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

/// Brightness 0..255 that one fifth of the upper half of a part exceeds. By day at least so much is sky or stands in the
/// sun, also in front of a dark road or under trees. At night headlights and lamps are bright too, but they fill less.
float skylight(const Image& image, const Part& part);

/// Whether it is night. It begins with the first dark picture and ends the sooner, the brighter it is: after 5 s at 105,
/// after 1 s at 185. So neither street lamps make it day nor a cloud night. The first picture decides at once.
class Night {
public:
    bool at(Time t, float skylight);
private:
    bool  night_ = true;
    float light_ = 0;                      ///< Seen since the last picture that was not bright
    Time  before_ = -1e18;                 ///< Picture before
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
