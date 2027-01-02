#ifndef MILES_SLAM_ESTIMATOR_HPP
#define MILES_SLAM_ESTIMATOR_HPP

/// @file estimator.hpp
/// @brief From tracks and motion samples to the pose: start, window of key pictures, size check, states. One thread, no clock,
/// no pictures: the same input gives the same bits. Work package 1.

#include "miles/motion.hpp"
#include "miles/slam.hpp"
#include "slam/tracks.hpp"
#include <array>
#include <memory>

namespace miles::slam {

/// A point of the window in the present picture.
struct Placed {
    uint32_t id = 0;
    float    depth = 0, sigma = 0;                  ///< Along the axis of the camera [m]
};

class Estimator {
public:
    Estimator();
    ~Estimator();
    void start(const SlamSetup& setup);
    void reset(const SlamSetup& setup);             ///< New piece

    /// Each in the order of its own time. Samples of the last 12 s are kept here.
    void accel(Time t, const Vec3& force);
    void gyro(Time t, const Vec3& rate);
    void gps(const GpsFix& fix);
    void speedHint(Time t, float speed, float sigma);

    /// Turn of the camera between two pictures by the gyroscope alone, offsets taken off: see Turn3 in front_end.hpp.
    std::array<double, 9> cameraTurn(Time from, Time to) const;
    /// True if the motion samples reach up to the picture taken at `t`. Otherwise wait a moment, or go on after 0.15 s with what is there.
    bool covers(Time t) const;
    /// One picture. Every one is used for a pose; only those with `key` enter the window.
    void add(const Tracks& tracks);

    const SlamPose& pose() const;                   ///< Of the picture added last
    /// That pose carried on by the motion samples to `t`, at most 0.3 s further.
    SlamPose ahead(Time t) const;
    const std::vector<Placed>& placed() const;      ///< For the picture added last
    float lensHeight() const;                       ///< 0 = not known
    SlamSetup learned() const;
    float windowMs() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace miles::slam

#endif
