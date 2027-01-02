#ifndef MILES_WAY_BACK_HPP
#define MILES_WAY_BACK_HPP

/**
 * @file way_back.hpp
 * @brief Remembers the way that was driven and leads back along it, also while GPS is gone.
 *
 * Three sets of axes:
 *  - Level axes of slam.hpp: never jump, drift slowly.
 *  - Way axes: level metres in which the recorded way lies, x and y horizontal, z down. They are the level axes of the first pose;
 *    a new piece after a loss is laid into them. The recorded way is never bent afterwards in version 1.
 *  - Map: latitude, longitude, height; joined to the level axes by four numbers (PlaceJoin).
 *
 * Places are NOT recognised by pictures: from the opposite direction that failed in every test. Going back lives from the
 * odometry, from GPS where there is some, and from the shape of the way itself, which holds the car ACROSS the way, not along it.
 */

#include "miles/motion.hpp"
#include "miles/slam.hpp"
#include "miles/types.hpp"
#include <memory>
#include <string>
#include <vector>

namespace miles {

struct MapPlace {
    double lat = 0, lon = 0;                        ///< [deg]
    float  altitude      = 0;                       ///< [m]
    float  heading       = 0;                       ///< Of the view, clockwise from north [rad]
    float  sigma         = kInf;                    ///< Horizontal [m]
    float  heading_sigma = kInf;                    ///< [rad]
    bool   known         = false;                   ///< False: lat to heading mean nothing
    bool   estimated     = true;                    ///< No good fix for the last 3 s: say so on the screen
};

/**
 * Joins level axes and map: shift in three directions and one turn, from pairs of a pose and a fix.
 * It may be wrong or jump without any harm to the pose itself. A change is shown little by little, over about 5 s.
 */
class PlaceJoin {
public:
    PlaceJoin();
    ~PlaceJoin();
    /// `pose`: at the time of the fix. Fixes that contradict the pose are left out (reflections, jamming).
    void add(const GpsFix& fix, const SlamPose& pose);
    /// Where a pose lies on the map. Known from about 30 m of way with GPS on.
    MapPlace place(const SlamPose& pose) const;
    /// The other way round, for fixes while SLAM is lost: level axes. False if nothing is joined.
    bool level(double lat, double lon, double& x, double& y) const;
    void reset();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

/// One place of the recorded way. One about every 2 m.
struct WayPoint {
    float x = 0, y = 0, down = 0;                   ///< Way axes [m]
    float sigma = 0;                                ///< Against the beginning of the way [m]
    float side = 0, nose = 0;                       ///< Lean of the car there, signs as in Tilt [rad]
    bool  estimated = false;                        ///< Recorded without GPS
    bool  gap = false;                              ///< Between the point before and this one nothing was recorded
};

/// For drawing. Never changed once it is published.
struct WayLine {
    std::vector<WayPoint> points;                   ///< From the start to now
    bool     north_known = false;
    float    north = 0;                             ///< Direction of north in the way axes, clockwise from x [rad]
    float    car_x = 0, car_y = 0, car_heading = 0; ///< Own car in the way axes [m], [rad]
    uint32_t version = 0;                           ///< Changes when points were added
};

enum class WayState : uint8_t {
    EMPTY,           ///< Less than 20 m recorded
    FORWARD,         ///< Recording; going back was not asked for
    ON_WAY,          ///< Back on the recorded way: arrow and distance can be used
    BESIDE,          ///< Away from it: the arrow points to the nearest place of it that leads back
    UNSURE,          ///< Place or direction are too uncertain for an arrow: show the line without one
    ARRIVED          ///< Within 15 m of the start, or within the uncertainty if that is more
};

struct WayGuide {
    WayState state = WayState::EMPTY;
    float arrow       = 0;                          ///< To the point to steer for, clockwise from the nose of the car [rad]
    float arrow_sigma = kInf;                       ///< An arrow is shown only below 0.44 rad (25 degrees)
    float left        = 0;                          ///< Along the way back to its start [m]
    float aside       = 0;                          ///< From the car to the way, positive = the way lies to the right [m]
    float sigma       = kInf;                       ///< Of the own place against the recorded way [m]
    float bend        = 0;                          ///< Next bend of more than 30 degrees, clockwise when driving back, 0 = none within 150 m [rad]
    float bend_in     = 0;                          ///< Distance to it [m]
    bool  estimated   = true;                       ///< No good fix for the last 3 s
};

/**
 * Not for several threads at once: OffRoad locks it. line() gives a copy that anybody may keep.
 * The file grows by one record per point and survives a crash; opening it again goes on with the same way.
 */
class WayMemory {
public:
    WayMemory();
    ~WayMemory();

    /// Empty path: only in memory. If the file exists, its way is read and goes on after a gap. False: it cannot be written; it works all the same.
    bool open(const std::string& path);
    void close(bool keep);                          ///< keep = false deletes the file

    /// 2 to 20 times per second. Adds a point every 2 m of way. Nothing is added while standing, LOST or OFF.
    void add(const SlamPose& pose);
    /// Joins way and map, and records the way from GPS alone while `pose` is LOST or OFF.
    void gps(const GpsFix& fix, const SlamPose& pose);

    /// The driver wants to go back. From now on nothing new is recorded while the car is on the way.
    void goBack(bool on);
    bool goingBack() const;

    WayGuide guide(const SlamPose& pose);
    MapPlace onMap(const SlamPose& pose) const;
    std::shared_ptr<const WayLine> line() const;
    double   length() const;                        ///< Of the recorded way [m]

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace miles

#endif
