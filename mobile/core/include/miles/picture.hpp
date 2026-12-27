#ifndef MILES_PICTURE_HPP
#define MILES_PICTURE_HPP

#include "miles/types.hpp"

namespace miles {

/**
 * Turns a camera buffer upright and converts it to RGB and gray (BT.601, full
 * range). Pictures wider or higher than `max_side` are reduced by an integer
 * factor; `out.cam` is scaled to match. Reuses the memory in `out`.
 * Without `colour` only gray is made and `out.rgb` stays empty.
 * Returns false if the buffer description makes no sense.
 */
bool convert(const Picture& in, int max_side, Image& out, bool colour = true);

} // namespace miles

#endif
