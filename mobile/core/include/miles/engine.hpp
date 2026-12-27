#ifndef MILES_ENGINE_HPP
#define MILES_ENGINE_HPP

#include "miles/motion.hpp"
#include "miles/source.hpp"
#include "miles/tracker.hpp"
#include "miles/warnings.hpp"
#include <functional>
#include <memory>

namespace miles {

struct EngineConfig {
    std::string  detector_model;      ///< File paths
    std::string  sign_model;          ///< Empty = no sign reading
    int          threads = 2;         ///< For the neural networks
    VehicleShape car;
    WarningSettings warnings;
};

/// Everything the tracker gets from one picture.
struct TrackerInput {
    Time       t = 0;
    Intrinsics cam;
    CameraPose pose;
    EgoMotion  ego;
    LaneState  lanes;
    std::vector<Detection> detections;
};

/**
 * Runs everything that happens while driving. Threads: sensors may push from any
 * thread, picture() belongs to one vision thread and takes as long as the
 * analysis, stateAt() is quick and may be called for every drawn image.
 */
class Engine : public StateSource {
public:
    Engine();
    ~Engine() override;

    /// False if a named model could not be loaded. Everything that does not need it works all the same.
    bool start(const EngineConfig& config);
    void configure(const VehicleShape& car, const WarningSettings& warnings);
    void setTier(int tier);           ///< 0..2, chosen from phone temperature and speed

    void imu(Time t, const Vec3& accel, const Vec3& gyro);
    void gps(const GpsFix& fix);
    void pressure(Time t, float hpa);
    void picture(const Picture& p);

    bool stateAt(Time t, LiveState& out) override;

    CameraPose pose() const;          ///< To save between trips
    void       restorePose(const CameraPose& p);
    void       recalibrate();

    bool startTrip(const std::string& path, const std::string& info_json);
    bool stopTrip();                  ///< False if none was running or anything could not be written

    /// Hands out what the tracker gets, from the vision thread. For desktop tools: tools/drive/replay.cpp
    /// repeats tracking and warnings from it. Call it before the first picture.
    void watch(std::function<void(const TrackerInput&)> watcher);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace miles

#endif
