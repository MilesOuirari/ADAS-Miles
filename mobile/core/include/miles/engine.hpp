#ifndef MILES_ENGINE_HPP
#define MILES_ENGINE_HPP

#include "miles/motion.hpp"
#include "miles/source.hpp"
#include "miles/tracker.hpp"
#include "miles/warnings.hpp"
#include <functional>
#include <memory>

namespace miles {

class OffRoad;
struct OffRoadConfig;

struct EngineConfig {
    std::string  detector_model;      ///< File paths
    std::string  sign_model;          ///< Empty = no sign reading
    std::string  facing_model;        ///< Closer look at single road users: direction and size. Empty = none
    std::string  scene_model;         ///< Road surface and what stands beside it. Empty = only traffic lights, if the detector knows them
    int          threads = 2;         ///< For the neural networks
    int          scene_threads = 1;   ///< For the scene network on the processor; it works beside the others
    int          closer_looks = 8;    ///< Road users per picture for the facing network
    /// For recorded drives, whose pictures come faster or slower than the clock: picture() returns when the street
    /// around is finished too. On the phone nothing waits for that.
    bool         step_by_step = false;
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

    /// False if the detector or the signs could not be loaded. Everything that does not need them works all the same.
    /// The scene network opens in the background; without it or the facing network only their part is missing.
    bool start(const EngineConfig& config);
    void configure(const VehicleShape& car, const WarningSettings& warnings);
    /// 0..2, chosen from phone temperature and speed. `street`: a lower one for the scene network, which is the first to
    /// step back. At 0 it rests.
    void setTier(int tier, int street = 2);
    void setSurroundings(bool on);    ///< The street around: computed and shown, or nothing of it. On by default

    /// Own movement from the camera alone: GPS and motion sensors say nothing to the analysis, the display and the warnings
    /// any more, only the place of the car still comes from them. An empty path ends that. `road_model` is the road network.
    /// Loads it, so call it from a background thread. False if it cannot be used; then everything stays as it was.
    bool setCameraOnly(const std::string& road_model, int threads = 2);

    /// Off-road mode on top of everything else; null ends it (`keep_way`: the file of the way stays). Ends the camera only mode.
    /// Opens the ground network, so call it from a background thread. Movement, warnings and trips of the engine do not use it.
    bool setOffRoad(const OffRoadConfig* config, bool keep_way = true);
    std::shared_ptr<OffRoad> offRoad() const;         ///< Null while it is off. Any thread
    /// As the sensors deliver them, 200 per second, body axes. Only for the off-road mode; imu() stays as it is.
    void accel(Time t, const Vec3& force);
    void gyro(Time t, const Vec3& rate);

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
