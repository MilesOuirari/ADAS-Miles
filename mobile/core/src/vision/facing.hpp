#ifndef MILES_VISION_FACING_HPP
#define MILES_VISION_FACING_HPP

#include "miles/types.hpp"
#include "letterbox.hpp"
#include <vector>

/**
 * A second, closer look at single road users: each is cut out of the picture and enlarged, a small
 * network (models/facing) tells its direction and size. It sees front and rear of a car far better
 * than the network that looks at the whole street at once.
 */
namespace miles::facing {

constexpr int kNumbers = 19;               ///< 16 directions, logs of length, width, height

/// The part of the picture around a box: a square with some room, clipped at the edge of the picture.
Part around(const Box& box, int picture_width, int picture_height);

/// Numbers of the road users worth a closer look, at most `most`. The largest come every time, the others in
/// turn: `round` counts the pictures. Those too small to show a direction are left out.
std::vector<size_t> choose(const std::vector<Detection>& found, int most, unsigned round);

/// Takes direction and size from the raw numbers of the network. Damaged numbers change nothing.
void take(const float* raw, Detection& d);

/// Leaves of the answer only what a picture can show. `closer`: it comes from a closer look.
/// Front and rear of a vehicle look alike in a `dark` picture, where the network takes headlights for rear lamps, and in
/// one that is too small: then both opposite directions get the same share, and only its movement can tell which one it is.
/// People and two-wheelers are often turned round by day too: their direction counts only if a closer look was clear.
void doubt(Detection& d, bool closer, bool dark, int picture_width);

} // namespace miles::facing

#endif
