#ifndef MILES_ROAD_NET_OUTPUT_HPP
#define MILES_ROAD_NET_OUTPUT_HPP

#include "miles/road_net.hpp"

namespace miles {
namespace road_net {

constexpr int kSteps = 33;                     ///< Places along the road: 192 m * (i / 32)²
float stepAt(int i);

/// The numbers of one pass. Mean values first, then as many logarithms of their standard deviation.
struct Raw {
    const float* lanes;                        ///< 4 lines x 33 steps x (y, z), 528 numbers: far left, left, right, far right
    const float* lane_chances;                 ///< 4 x 2 logits, the second one counts
    const float* edges;                        ///< 2 x 33 x (y, z), 264 numbers
    const float* leads;                        ///< 3 vehicles x 6 moments x (x, y, speed, acceleration), 144 numbers
    const float* lead_chances;                 ///< 3 logits
    const float* motion;                       ///< Speed forward, right, down [m/s]; turning about these axes [rad/s]; 12 numbers
    const float* ground;                       ///< Place of the road below the lens: forward, right, down [m] ..., 12 numbers
};

/// Height of the lens the network assumed [m].
float assumedHeight(const Raw& raw);

/// Real height / assumed height for a lens in a usual place. The network takes the road for 5 % lower than its own lines say.
constexpr float kUsualHeight = 1 / 1.05f;

/// `height`: real height of the lens / assumed height. `apart`: real time between the pictures [s].
void read(const Raw& raw, float height, float apart, RoadLook& out);

} // namespace road_net
} // namespace miles

#endif
