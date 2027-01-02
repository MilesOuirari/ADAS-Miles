#ifndef MILES_SLAM_HPP
#define MILES_SLAM_HPP

/**
 * @file slam.hpp
 * @brief Own movement in three dimensions from one camera and the motion sensors, without lanes, roads or GPS.
 *
 * Axes, all right-handed:
 *  - Body:   those of the motion sensors in the core. x viewing direction of the phone, y right, z DOWN in the upright picture.
 *            At rest the accelerometer shows (0, 0, -9.81). Origin: the lens.
 *  - Level:  x horizontal, the viewing direction when the drive began, y to the right of it, z DOWN along gravity. Origin: the lens
 *            when the drive began. These axes never jump, whatever GPS says. North is not known here: see way_back.hpp.
 *  - Camera: right, down, ahead. A direction d in body axes is Exp(SlamSetup::turn) * (d.y, d.z, d.x) in camera axes.
 *
 * Metres, seconds, radians. Every sigma is one standard deviation; infinite = not known.
 * The size of everything comes from the motion sensors while the car shakes, brakes or climbs, and from the speed of GPS. On a smooth
 * road at steady speed without GPS nobody can know it: then size_sigma grows and has to be believed.
 */

#include "miles/motion.hpp"
#include "miles/types.hpp"
#include <array>
#include <cmath>
#include <memory>
#include <vector>

namespace miles {

enum class SlamState : uint8_t {
    OFF,
    STARTING,        ///< Tilt and turning are known, the speed is not certain yet: see size_sigma
    TRACKING,
    COASTING,        ///< The picture shows nothing useful (dust, sun, dark, blur): motion sensors alone, for seconds only
    LOST             ///< Place and speed mean nothing. It begins again by itself
};

/// What belongs to this phone in this holder. Kept by the app between drives.
struct SlamSetup {
    float clock_offset      = 0;        ///< Added to the time of a picture it gives the time of the sensors [s]
    Vec3  turn;                         ///< Turn of the camera against the body as a rotation vector, camera axes [rad]. A phone: nearly 0
    Vec3  lens;                         ///< Lens seen from the motion sensors, body axes [m]. A phone: 0. Never learned
    Vec3  gyro_offset;                  ///< Shown at rest [rad/s]
    float accel_size        = 1;        ///< True acceleration = this times the shown one
    float lens_height       = 0;        ///< Above the ground under the wheels [m], 0 = not known
    float lens_height_sigma = kInf;
    /// For recorded drives: offer() waits for the picture before, and the same file gives the same result bit by bit.
    bool  step_by_step      = false;
};

/// Where the lens is and how it moves.
struct SlamPose {
    Time      t = 0;
    SlamState state = SlamState::OFF;
    /// Counts up when tracking began again after LOST. Place and heading go on from the last estimate, but only dead reckoning
    /// ties them to what was before: place_sigma jumps up.
    uint32_t  piece = 0;
    /// Counts the corrections of the size. Maps of the near ground made before are too large or too small by some per cent.
    uint32_t  resized = 0;
    std::array<double, 3> place{};                  ///< Level axes [m]
    std::array<double, 4> turn{{1, 0, 0, 0}};       ///< Body to level as a unit quaternion w, x, y, z
    std::array<float, 3>  speed{};                  ///< Body axes [m/s]
    std::array<float, 3>  rate{};                   ///< Turning about the body axes, offset taken off [rad/s]
    double way = 0;                                 ///< Driven since the start [m]
    float  place_sigma   = kInf;                    ///< Horizontal, against the beginning of the piece [m]
    float  heading_sigma = kInf;                    ///< Against the beginning of the piece [rad]
    float  tilt_sigma    = kInf;                    ///< Of both lean angles [rad]
    float  speed_sigma   = kInf;                    ///< [m/s]
    /// Share by which all lengths may be wrong together, 0.05 = 5 %. Never below 0.05 without GPS. While STARTING: how far
    /// apart the windows still are that were begun with different speeds.
    float  size_sigma    = kInf;
    bool   standing      = false;
    bool   sliding       = false;                   ///< The car moves sideways over the ground
    int    points        = 0;                       ///< Points in the picture that agree with this movement
};

/// Body axes of a pose seen from the level axes: turn applied to (1,0,0), (0,1,0), (0,0,1).
inline std::array<std::array<double, 3>, 3> bodyAxes(const SlamPose& p) {
    const double w = p.turn[0], x = p.turn[1], y = p.turn[2], z = p.turn[3];
    return {{{{1 - 2 * (y * y + z * z), 2 * (x * y + w * z), 2 * (x * z - w * y)}},
             {{2 * (x * y - w * z), 1 - 2 * (x * x + z * z), 2 * (y * z + w * x)}},
             {{2 * (x * z + w * y), 2 * (y * z - w * x), 1 - 2 * (x * x + y * y)}}}};
}
/// Direction of view on the ground plan, clockwise from the x axis of the level axes [rad].
inline float levelHeading(const SlamPose& p) {
    const auto axes = bodyAxes(p);
    return static_cast<float>(std::atan2(axes[0][1], axes[0][0]));
}

/// A point of the ground or of things beside it, seen in one picture and placed by several.
struct SlamPoint {
    float u = 0, v = 0;                             ///< Pixels of the upright picture that `SlamView::cam` describes
    float depth = 0;                                ///< Straight ahead of the camera, along its axis [m]
    float sigma = kInf;                             ///< Of the depth [m]
};

/// What is known about one picture. Never changed once it is published.
struct SlamView {
    SlamPose   pose;                                ///< In the middle of its exposure
    Intrinsics cam;                                 ///< Of the whole upright picture as it was offered
    Vec3       turn;                                ///< As in SlamSetup
    std::vector<SlamPoint> points;                  ///< Those in the estimator and others that are only followed, 30 to 250
    float      lens_height = 0;                     ///< [m], 0 = not known
};

/// What it costs, typical times [ms].
struct SlamTimes {
    float take = 0;                                 ///< Copy of the picture, on the thread of the caller
    float track = 0, corners = 0;                   ///< Per picture
    float window = 0;                               ///< Per key picture
    float picture = 0;                              ///< All together per picture
    float pictures_per_second = 0;                  ///< That arrived and were used
    uint32_t dropped = 0;                           ///< Pictures that came while it was busy
    uint32_t lost = 0;                              ///< How often it began again
};

/**
 * Runs on a thread of its own. accel(), gyro(), gps(), at(), view() may be called from any thread and never wait for the work;
 * offer() belongs to one thread, start() and stop() to one.
 */
class Slam {
public:
    Slam();
    ~Slam();
    Slam(const Slam&) = delete;
    Slam& operator=(const Slam&) = delete;

    void start(const SlamSetup& setup);
    void stop();                                    ///< State OFF afterwards
    /// Phone turned in the holder, another lens, clock set back: a new piece with new mounting numbers.
    void reset(const SlamSetup& setup);

    /// As the sensors deliver them, not smoothed and not brought to common times: 100 to 500 per second each, body axes.
    void accel(Time t, const Vec3& force);          ///< [m/s²]
    void gyro(Time t, const Vec3& rate);            ///< [rad/s]
    /// Only its speed enters here, never the place: a false place cannot bend the way. See PlaceJoin.
    void gps(const GpsFix& fix);
    /// Speed from elsewhere, e.g. the road network on a smooth road. Not needed.
    void speedHint(Time t, float speed, float sigma);

    /// One picture. Copies what it needs at half size and returns within about a millisecond. False: busy or not usable, dropped.
    /// `exposure`, `readout`: of the picture, from the first row of the buffer to the last one [s], 0 = not known.
    /// Needs at least 10 pictures per second, 15 to 20 are better. Without setup.step_by_step it never waits.
    bool offer(const Picture& picture, float exposure, float readout);
    /// 0 = phone hot: fewer points; 1 = normal; 2 = as many as useful. It never rests by itself.
    void setTier(int tier);

    /// Pose at `t`: between stored ones of the last 5 s, or carried on by the motion sensors for at most 0.3 s beyond the last.
    SlamPose at(Time t) const;
    /// The picture nearest to `picture`, at most 0.03 s away, of the last 2 s; else null.
    std::shared_ptr<const SlamView> view(Time picture) const;
    /// Newest one, null before the first.
    std::shared_ptr<const SlamView> view() const;

    SlamSetup learned() const;                      ///< To keep for the next drive
    SlamTimes times() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace miles

#endif
