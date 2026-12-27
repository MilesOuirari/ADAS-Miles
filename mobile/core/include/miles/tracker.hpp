#ifndef MILES_TRACKER_HPP
#define MILES_TRACKER_HPP

#include "miles/types.hpp"
#include <memory>

namespace miles {

struct VehicleShape {
    float width          = 1.85f;   ///< Own car without mirrors [m]
    float lens_to_bumper = 1.70f;   ///< Camera to front bumper [m]
    float lens_offset    = 0.0f;    ///< Camera right of the car's middle line [m]
};

/**
 * Follows road users over time and works out how far away they are.
 *
 * Distance comes from independent cues, each with its own uncertainty: where
 * the wheels touch the road, how wide the vehicle type usually is (learned per
 * vehicle while it is close), and how fast it grows in the picture.
 */
class Tracker {
public:
    explicit Tracker(const VehicleShape& own = {});
    ~Tracker();

    void setOwnCar(const VehicleShape& own);
    void reset();

    /// One analysed picture. `detections` may be empty.
    void update(Time t, const Intrinsics& cam, const CameraPose& pose, const EgoMotion& ego,
                const LaneState& lanes, const std::vector<Detection>& detections);

    /// All confirmed road users extrapolated to `t`, nearest first.
    std::vector<Track> tracks(Time t) const;

    /// Vehicle in the own path that limits our speed, 0 = none. Stable over short gaps.
    uint32_t leadId() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace miles

#endif
