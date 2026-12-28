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

/// Whether the lamps of a vehicle in a dark picture speak against its direction: white ones on both sides although it is
/// said to drive away, or red ones although it is said to come.
bool againstLamps(const Image& image, const Detection& d);

/// People and two-wheelers are often turned round by the network. Takes the answer away unless a closer look (`closer`)
/// gave a clear one, for people also if they are small in the picture: then only their movement tells the direction.
/// So it is with other vehicles in a `dark` picture, where the network takes headlights for rear lamps, but every closer look counts.
void doubt(Detection& d, bool closer, bool dark, int picture_width);

} // namespace miles::facing

#endif
