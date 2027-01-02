#ifndef MILES_DRIVE_EYE_MOTION_HPP
#define MILES_DRIVE_EYE_MOTION_HPP

#include "miles/road_net.hpp"
#include <condition_variable>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

namespace miles {

/// Where the car drives to as seen by the camera: the angles of CameraPose.
struct Heading { float pitch = 0, yaw = 0; };

/**
 * Own movement from single looks at the road, each of which tells the mean speed of the 0.2 s before it.
 * Smooths them and bridges the time until the next one.
 */
class SeenMotion {
public:
    void reset() { *this = SeenMotion(); }
    /// `pose`: what the look was taken with; the directions in `look` are relative to it.
    void add(Time t, const RoadMotion& look, const CameraPose& pose);
    /// speed_sigma is infinite when nothing was seen lately. Slope and place stay unknown.
    EgoMotion at(Time t) const;
    /// False until enough straight road was seen.
    bool heading(Heading& out) const;

private:
    Time   t_ = -1e18;                        ///< Of the speed
    double speed_ = 0, accel_ = 0, yaw_rate_ = 0;
    double ss_ = 0, sa_ = 0, aa_ = 0;         ///< Covariance
    int    odd_ = 0;                          ///< Looks in a row that did not fit
    bool   known_ = false;
    std::deque<Heading> headings_;
};

/// Runs the road network beside the analysis, about five times per second, and keeps what it says about the own movement.
class EyeMotion {
public:
    ~EyeMotion();
    /// Takes up to some seconds. Call it once, before everything else.
    bool open(const std::string& path, int threads);
    /// From the vision thread, every picture. `height` of the lens if it was measured earlier, otherwise 0: then the
    /// network guesses it, and with it the speed. `wait`: for recorded drives, until the look before this one is finished.
    void offer(const Picture& p, const CameraPose& pose, float height, bool wait);
    void reset();
    EgoMotion at(Time t) const;
    bool heading(Heading& out) const;

private:
    void work();

    RoadNet net_;                             ///< Belongs to the thread after open()
    std::thread thread_;
    mutable std::mutex mutex_;
    std::condition_variable wake_;
    SeenMotion motion_;
    bool stop_ = false, busy_ = false, again_ = false;
    Time last_ = -1e18;
    // The picture that is looked at. The thread has it while busy_.
    std::vector<uint8_t> bytes_;
    Picture    picture_;
    CameraPose pose_;
};

} // namespace miles

#endif
