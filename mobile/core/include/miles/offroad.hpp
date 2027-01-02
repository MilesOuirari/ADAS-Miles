#ifndef MILES_OFFROAD_HPP
#define MILES_OFFROAD_HPP

/**
 * @file offroad.hpp
 * @brief The off-road mode: joins tilt meter, SLAM, way back and terrain. The engine owns one and only passes things on.
 */

#include "miles/motion.hpp"
#include "miles/slam.hpp"
#include "miles/terrain.hpp"
#include "miles/types.hpp"
#include "miles/way_back.hpp"
#include <memory>
#include <string>

namespace miles {

/// Lean of the CAR against level ground.
struct Tilt {
    Time  t = 0;
    float side  = 0;                                ///< Positive = leans to the right, the right wheels are lower [rad]
    float nose  = 0;                                ///< Positive = nose up [rad]
    float sigma = kInf;                             ///< [rad]; above 0.1 show nothing
    bool  zeroed = false;                           ///< The driver has set zero on level ground in this holder
};

/// How the phone sits in the car: the lean it shows while the car stands level.
struct TiltZero {
    float side = 0, nose = 0;                       ///< [rad]
    float yaw  = 0;                                 ///< Phone looks to the right of the driving direction, as CameraPose::yaw [rad]
    bool  set  = false;
};

/**
 * Lean from gyroscope and accelerometer. Needs no camera, no SLAM and no GPS, so it keeps working when SLAM is lost; with the speed of
 * either of them it is about twice as good. In a standing car it works from the first second. Begun while driving it knows nothing until
 * two fixes have told what belongs to braking and bends, or without GPS for 10 s: sigma is 15 degrees then. Any thread.
 */
class TiltMeter {
public:
    TiltMeter();
    ~TiltMeter();
    void reset();
    void accel(Time t, const Vec3& force);          ///< As in Slam
    void gyro(Time t, const Vec3& rate);
    void gps(const GpsFix& fix);                    ///< Its speed tells what belongs to gaining speed and to bends
    void slam(const SlamPose& pose);                ///< While TRACKING it takes over, without a jump
    void setZero(const TiltZero& zero);             ///< From the last drive
    /// "The car stands level now." False while it moves or shakes; then nothing changes.
    bool zeroNow(Time t);
    /// How far the phone looks to the right of the driving direction. Where "level" is does not change with it.
    void setYaw(float yaw);
    TiltZero zero() const;
    Tilt at(Time t) const;                          ///< Newest one; not known when the samples ended more than a second before `t`
    bool standing() const;                          ///< For a second already: zeroNow() would work
    /// 1 = the car rolls forwards, -1 = backwards, 0 = nobody knows. From the accelerometer while it gains speed after standing, and from GPS.
    int  rolling() const;
    void setRolling(int way);                       ///< The same from the course of GPS and the direction of the nose: WayMemory::rolling()

    /// Lean and turning of the phone from the motion sensors alone, as a pose with the state OFF: turn, rate, standing, tilt_sigma
    /// and heading_sigma, infinite without a gyroscope. The heading counts from the start and drifts slowly; `piece` counts the
    /// resets. It carries the direction of the way back while SLAM is off or lost.
    SlamPose held(Time t) const;
    void setOffset(const Vec3& gyro_offset);        ///< From the last drive
    Vec3 offset() const;                            ///< Learned while standing, else as set
    float shaking() const;                          ///< Spread of the vertical acceleration over half a second [m/s²]

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

struct OffRoadConfig {
    std::string way_file;                           ///< Empty = the way is only kept in memory
    std::string ground_model;                       ///< Empty or not usable: no colours of the ground, everything else works
    int         threads = 2;                        ///< For the network
    SlamSetup   slam;
    TiltZero    zero;
    bool        same_drive = false;                 ///< The mode was only switched off for a while, or the app crashed: a way in the file goes on wherever the car is
    bool        trust_slam = true;                  ///< False: SLAM runs and can be recorded, but tilt, place and way back behave as without it
};

/// Everything the screen shows, at one moment.
struct OffRoadState {
    Time      t = 0;
    Tilt      tilt;
    SlamPose  pose;                                 ///< Of SLAM, also when it is not trusted
    bool      slam_trusted = true;                  ///< As in OffRoadConfig. If not, the packet says that SLAM is OFF
    WayGuide  way;
    MapPlace  place;
    double    recorded = 0;                         ///< Length of the recorded way [m]
    bool      going_back = false;                   ///< Asked for, perhaps by the drive that recorded the way
    float     climbed  = 0;                         ///< Height against the start, from the barometer or GPS, positive up [m]
    bool      climbed_known = false;
    float     speed = 0, speed_sigma = kInf;        ///< Of SLAM, else of GPS [m/s]
    bool      standing = false;                     ///< For a second already: zeroNow() would work
    SlamTimes times;
    bool      ground_ready = false;                 ///< The network is open
    float     ground_per_second = 0;
};

/**
 * Threads: accel(), gyro(), gps(), pressure(), at(), line(), terrain() from any thread; offer(), look() from the vision thread.
 * Nothing here waits for the work of SLAM or of the network, except with slam.step_by_step: then there is no thread besides that of
 * SLAM, the work is done by whoever calls, and the way runs one picture behind.
 */
class OffRoad {
public:
    OffRoad();
    ~OffRoad();                                     ///< Ends all threads, keeps the file of the way
    bool start(const OffRoadConfig& config);        ///< False only if sensors and camera can never work together
    void stop(bool keep_way);
    void reset(const SlamSetup& setup);             ///< Phone turned in the holder: zero and mounting are forgotten, the way stays

    void accel(Time t, const Vec3& force);
    void gyro(Time t, const Vec3& rate);
    void gps(const GpsFix& fix);
    void pressure(Time t, float hpa);
    /// Every picture of the camera, before anybody decides to skip it.
    bool offer(const Picture& picture, float exposure, float readout);
    /// True if the ground network is free and rested enough to take the picture of this time.
    bool wantsImage(Time t) const;
    /// Copies it. `horizon`: height of the horizon in it [px], e.g. from the camera pose.
    void look(const Image& image, float horizon);
    void setTier(int tier);                         ///< 0..2 as Engine::setTier

    bool zeroNow(Time t);
    void setYaw(float yaw);                         ///< As in TiltMeter, from the camera pose; 0 while nobody knows it
    void goBack(bool on);
    void newWay();                                  ///< Forgets the recorded way, its file too, and begins a new one here

    bool at(Time t, OffRoadState& out) const;       ///< False before the first sensor sample and after stop()
    std::shared_ptr<const WayLine> line() const;
    std::shared_ptr<const TerrainSheet> terrain() const;
    SlamSetup setup() const;                        ///< Learned: to keep for the next drive
    TiltZero  zero() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

/// Flat form for the app, a packet of its own: nothing changes in packet.hpp. Mirrored in OffRoadPacket.kt. Angles in radians,
/// unknown = NaN.
enum OffRoadField : int {
    OR_VERSION, OR_TIME,
    OR_SIDE, OR_NOSE, OR_TILT_SIGMA, OR_ZEROED,
    OR_SLAM_STATE, OR_PIECE, OR_SPEED, OR_SPEED_SIGMA, OR_SIZE_SIGMA, OR_STANDING, OR_SLIDING, OR_POINTS,
    OR_WAY_STATE, OR_ARROW, OR_ARROW_SIGMA, OR_LEFT, OR_ASIDE, OR_WAY_SIGMA, OR_BEND, OR_BEND_IN, OR_RECORDED, OR_GOING_BACK,
    OR_PLACE_KNOWN, OR_LAT, OR_LON, OR_ALTITUDE, OR_HEADING, OR_PLACE_SIGMA, OR_ESTIMATED,
    OR_CLIMBED,
    OR_PICTURES_PER_SECOND, OR_SLAM_MS, OR_LOST, OR_GROUND_PER_SECOND,
    OR_SIZE
};
constexpr int kOffRoadVersion = 2;
void packOffRoad(const OffRoadState& s, double* out);           ///< OR_SIZE doubles

/// What the app keeps between drives, per car and phone: 1 (kind of the list), clock_offset, turn x y z, gyro_offset x y z, accel_size,
/// lens_height, lens_height_sigma, zero.side, zero.nose, zero.yaw, zero.set (0 or 1).
constexpr int kOffRoadKept = 15;
void keepOffRoad(const SlamSetup& setup, const TiltZero& zero, float* out);
bool takeOffRoad(const float* kept, int count, SlamSetup& setup, TiltZero& zero);       ///< False if it makes no sense

} // namespace miles

#endif
