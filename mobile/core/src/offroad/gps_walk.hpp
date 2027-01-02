#ifndef MILES_OFFROAD_GPS_WALK_HPP
#define MILES_OFFROAD_GPS_WALK_HPP

/// @file gps_walk.hpp
/// @brief Place and direction of the car from GPS and the gyroscope, without any picture. What the way back lives from while SLAM is off or lost.

#include "offroad/vec.hpp"

namespace miles::offroad {

/**
 * Carries the place on between two fixes with the speed of GPS and the turning of the gyroscope, and learns where north is from the
 * course while the car rolls. So the direction stays right while standing, turning on the spot and driving backwards, where the
 * course of GPS alone says nothing. Axes: metres north and east of the first fix.
 *
 * The course tells where the car goes, not which end goes first: one that backs out of its place would be taken for one that drives off.
 * So the direction counts as unknown until the accelerometer, a speed nobody drives backwards, or a long way in one direction has told.
 */
class GpsWalk {
public:
    struct Place {
        bool   known = false;
        double north = 0, east = 0, heading = 0;    ///< [m], of the nose clockwise from north [rad]
        double sigma = 1e9, heading_sigma = 1e9;    ///< Along one axis [m], [rad]
        double speed = 0;                           ///< Negative = backwards [m/s]
        double altitude = 0;
        bool   has_altitude = false;
    };

    void reset() { *this = GpsWalk(); }
    /// Direction as the gyroscope carries it, from any zero. `source` names that zero: with another one the offset is taken over.
    void turn(Time t, double heading, int64_t source, bool standing);
    /// The phone sits differently: its turning says nothing about the nose until the car has rolled again.
    void forgetHeading();
    /// What the motion sensors feel: 1 = forwards, -1 = backwards, 0 = nobody knows. See TiltMeter::rolling.
    void feels(int way) { felt_ = way; }
    /// The same from course and nose, 0 = not rolling or not known.
    int  rolls() const { return nose_ ? going_ : 0; }
    /// False if it was left out because it contradicts what is known.
    bool fix(const GpsFix& f);

    Place at(Time t) const;
    bool  fresh(Time t) const { return t - last_fix_ < kFresh && t > last_fix_ - 5; }       ///< A good fix is there
    Time  lastFix() const { return last_fix_; }
    const MapMetres& map() const { return map_; }
    void  setMap(const MapMetres& m) { map_ = m; }              ///< Before the first fix: the origin of a way that goes on

    static constexpr double kFresh = 3;                         ///< [s]

private:
    enum { N, E, C, V };
    void predict(Time t, double turned);
    void measure(const double (&row)[4], double off, double sigma);
    double heading() const { return gyro_ + x_[C]; }

    MapMetres map_;
    double x_[4] = {};                              ///< North, east, offset of the direction, speed
    double var_[4][4] = {};
    Time   t_ = -1e18, last_fix_ = -1e18, last_seen_ = -1e18;
    double gyro_ = 0;
    int64_t source_ = -1;
    bool   begun_ = false, turned_known_ = false, standing_ = false;
    Time   odd_since_ = -1e18;                      ///< Fixes contradict since then
    void   learnCourse(const GpsFix& f, double speed, double speed_sigma);
    bool   back_ = false;                           ///< Driving backwards, if the nose is where heading() says
    bool   nose_ = false;                           ///< It is known which end is the nose
    int    felt_ = 0, going_ = 0;                   ///< By the accelerometer; by what was known since the car stood last
    double one_way_ = 0;                            ///< Rolled for so long without a turn back [s]
    Time   course_t_ = -1e18;
    int    odd_courses_ = 0;                        ///< So many in a row that fit neither nose nor tail
    struct Past { Time t = -1e18; double north = 0, east = 0; };
    std::array<Past, 32> past_{};                   ///< A fix is some tenths of a second old when it arrives
    size_t past_at_ = 0;
    double altitude_ = 0;
    bool   has_altitude_ = false;
    Time   altitude_t_ = 0;
};

} // namespace miles::offroad

#endif
