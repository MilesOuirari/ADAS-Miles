#ifndef MILES_SIGNS_VIEW_HPP
#define MILES_SIGNS_VIEW_HPP

#include "miles/types.hpp"

namespace miles {

/// A round sign found in a picture: centre and diameter in pixels.
struct Disc { float x = 0, y = 0, d = 0, score = 0; };

/**
 * Enlarges or reduces a square-pixel part of the picture. The part starts at x0, y0 and one
 * output pixel covers `step` x `step` picture pixels. When reducing, several points are
 * averaged, so that thin digits do not break up. Outside the picture the border is repeated.
 * `out` gets the planes R, G, B of width x height values 0..255.
 */
void cutView(const Image& image, float x0, float y0, float step, int width, int height, float* out);

/// Copies rows of a picture into the planes R, G, B, reduced by a whole number. width and
/// height count output pixels; the part must lie inside the picture.
void copyRows(const Image& image, int first_row, int reduce, int width, int height, float* out);

} // namespace miles

#endif
