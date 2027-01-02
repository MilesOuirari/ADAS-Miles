#ifndef MILES_ROAD_HPP
#define MILES_ROAD_HPP

#include "miles/motion.hpp"
#include "miles/types.hpp"
#include <memory>

namespace miles {

/// Projection between picture and road, assuming a road that is flat near the car.
struct RoadView {
    Intrinsics cam;
    CameraPose pose;
    float      pitch_offset = 0;   ///< Momentary, from EgoMotion

    /// Road point (vehicle frame) seen at a pixel; false above the horizon.
    bool  toRoad(float u, float v, float& x, float& y) const;
    /// Pixel of a point `z` metres above the road; false behind the camera.
    bool  toPixel(float x, float y, float z, float& u, float& v) const;
    float horizon(float u) const;  ///< Picture row of the horizon at column u
};

/// Finds lane markings with classical picture processing.
class LaneFinder {
public:
    LaneFinder();
    ~LaneFinder();
    void      reset();
    LaneState update(const Image& image, const CameraPose& pose, const EgoMotion& ego);

    /// Where the lane borders meet in the last picture; false if unclear.
    bool vanishingPoint(float& u, float& v, float& confidence) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

/**
 * Works out how the phone is mounted while driving: pitch and yaw from the
 * vanishing point, roll and a start value from gravity, height from lane width
 * and vehicle sizes. Starts again when the phone was moved.
 */
class Calibrator {
public:
    /// Where the car drives to, seen by somebody else. Takes the place of vanishing point and gravity.
    struct Direction { float pitch = 0, yaw = 0; };
    Calibrator();
    ~Calibrator();
    void       reset();
    void       restore(const CameraPose& saved);   ///< From the last trip; re-checked before use
    void       update(const Image& image, const LaneFinder& finder, const LaneState& lanes,
                      const EgoMotion& ego, const MotionFilter& motion, const Direction* course = nullptr);
    CameraPose pose() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

/// Notices when the camera cannot see enough to be trusted.
class SightCheck {
public:
    SightCheck();
    ~SightCheck();
    void       reset();
    Visibility update(const Image& image, const EgoMotion& ego);
    /// Optional: with a valid pose it knows where the horizon is and notices fog sooner.
    void       setPose(const CameraPose& pose);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace miles

#endif
