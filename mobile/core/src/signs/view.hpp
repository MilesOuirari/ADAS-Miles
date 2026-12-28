#ifndef MILES_SIGNS_VIEW_HPP
#define MILES_SIGNS_VIEW_HPP

#include "miles/types.hpp"

namespace miles {

/// A sign found in a picture: centre and size in pixels. A round sign has the diameter d, a yellow
/// board the height d and the width w.
struct Disc {
    float x = 0, y = 0, d = 0, score = 0;
    float w = 0;
    bool  board() const { return w > 0; }
};

/**
 * Enlarges or reduces a square-pixel part of the picture. The part starts at x0, y0 and one
 * output pixel covers `step` x `step` picture pixels. When reducing, several points are
 * averaged, so that thin digits do not break up. Outside the picture the border is repeated.
 * `out` gets width x height pixels, each R, G, B from 0 to 255.
 */
void cutView(const Image& image, float x0, float y0, float step, int width, int height, float* out);

/// Copies a part of a picture that starts at column x0 and row y0, reduced by a whole number. width and height
/// count output pixels; the part must lie inside the picture. A line of `out` holds `line` pixels.
void copyPart(const Image& image, int x0, int y0, int reduce, int width, int height, float* out, int line);

} // namespace miles

#endif
