#ifndef MILES_ROAD_CALIBRATION_GROUND_HPP
#define MILES_ROAD_CALIBRATION_GROUND_HPP

#include "miles/road.hpp"
#include <vector>

namespace miles {
namespace calib {

/// How far one patch of the road surface seemed to move between two pictures.
struct GroundShift {
    float x = 0, y = 0;               ///< Patch in the newer picture [m]
    float way = 0;                    ///< Driven in between [m]
    float dx = 0, dy = 0;             ///< Seen movement minus the driven one, in the view from above [m]
    float match = 0;                  ///< Correlation, 0..1
    float sharp_x = 0, sharp_y = 0;   ///< How clearly the best position stands out
};

/**
 * Follows the texture of the road in a view from above. With a correct camera
 * pose every patch moves exactly as far as the car drives; the differences
 * tell height, pitch, roll and yaw. No markings are needed.
 */
class GroundFlow {
public:
    void reset() { have_ = false; }
    /// Movement since the last call: `ahead` metres, `turn` radians to the right.
    /// True once the car has moved far enough for a comparison; `shifts` then holds the
    /// patches that were found again. `doubt` is the share by which the movement may
    /// differ from the expected one.
    bool update(const Image& image, const CameraPose& pose, float pitch_offset, float ahead, float turn,
                float doubt, std::vector<GroundShift>& shifts);

private:
    static constexpr float kCell = 0.05f;              // m
    static constexpr float kFrom = 4.6f, kTo = 19.0f;  // m ahead
    static constexpr float kSide = 3.0f;               // m to each side
    static constexpr int   kRows = static_cast<int>((kTo - kFrom) / kCell + 0.5f);
    static constexpr int   kCols = static_cast<int>(2 * kSide / kCell + 0.5f);

    void sample(const Image& image, const CameraPose& pose, float pitch_offset, std::vector<float>& out) const;

    std::vector<float> before_, now_;
    CameraPose pose_;                                  ///< Used for before_
    bool  have_ = false;
    float ahead_ = 0, turn_ = 0;
};

} // namespace calib
} // namespace miles

#endif
