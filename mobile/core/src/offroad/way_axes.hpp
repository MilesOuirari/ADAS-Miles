#ifndef MILES_OFFROAD_WAY_AXES_HPP
#define MILES_OFFROAD_WAY_AXES_HPP

/// @file way_axes.hpp
/// @brief Where the car is in the axes of the recorded way: by SLAM joined to the map, by SLAM alone, or by GPS alone.

#include "miles/way_back.hpp"
#include "offroad/gps_walk.hpp"
#include "offroad/way_file.hpp"
#include "offroad/way_guide.hpp"

namespace miles::offroad {

/// Where a place of the level axes lies in way axes while no GPS tells it.
struct Tie {
    bool   known = false;
    Flat   way;
    double down = 0, sigma = 0, heading_sigma = 0;
    uint32_t piece = 0;
};

struct WayAxes {
    WayOnMap  on_map;
    PlaceJoin join;
    GpsWalk   walk;
    Tie       tie;
    double accuracy = 5;                            ///< Of the last fix, along one axis [m]
    double look = 0;                                ///< Nose against the view of the phone, clockwise [rad]; from the direction SLAM moves in
    bool   look_known = false;

    /// Where the car is at `pose`, in way axes, before it is held against the way. Changes nothing. `last`: where it was before.
    Here locate(const SlamPose& pose, const Here& last, double driven) const;
    /// On the map. `here`: the same by locate(), for a way whose place on the map is known while nothing else tells it.
    MapPlace onMap(const SlamPose& pose, const Here& here) const;
    /// Sets the axes so that the car is at the start of the way now. They stay open until it has left.
    bool start(const SlamPose& pose);
    void setMap(double lat, double lon, double heading, const Here& h, double altitude);
    void learnLook(const SlamPose& pose, double dt);
    void tieTo(const SlamPose& pose, double x, double y, double down);
    /// While GPS knows the place, SLAM learns where it is on the way, so that it can go on when GPS is gone.
    void retie(const SlamPose& pose, const Here& here);
    void turned();                                  ///< The phone sits differently in its holder

private:
    bool   fromMap(double lat, double lon, double heading, Here& h) const;
    void   byWalk(const GpsWalk::Place& w, Here& h) const;
    double walkSigma(const GpsWalk::Place& w) const { return std::max(w.sigma, accuracy); }
    double lookSigma() const { return look_known ? 2 * kDegree : 6 * kDegree; }
};

} // namespace miles::offroad

#endif
