#ifndef MILES_OFFROAD_ROLLING_HPP
#define MILES_OFFROAD_ROLLING_HPP

/// @file rolling.hpp
/// @brief Forwards or backwards. GPS cannot tell: a car that backs out of its place has the same speed and course as one that drives off.

#include "offroad/vec.hpp"

namespace miles::offroad {

/**
 * Adds up what the accelerometer feels along the nose from the moment the car stood. That is off by a walking speed after some
 * seconds, but it has to tell two things apart only once, while the car gains speed: the sign does not change before the car stops again.
 */
class Rolling {
public:
    void reset() { *this = Rolling(); }
    /// The car stands, and this is what the accelerometer shows then.
    void stands(Time t, const D3& force);
    /// Between two samples the phone turned so that what stands still turned by `turn` in its axes.
    void turn(const D3& turn) { rest_ = turned(rest_, turn); }
    void add(double dt, const D3& force, const D3& forward);
    /// Speed of a fix, and "down" as it is believed now.
    void gps(Time t, double speed, const D3& down);
    /// From somebody who knows where the nose points. Only counts while nothing was felt.
    void told(int way) { if (way_ == 0 && !slow_) way_ = way; }
    int  way() const { return way_; }               ///< 1 forwards, -1 backwards, 0 nobody knows
    /// The same for what may be wrong now and then. Who was never seen standing, or rolled off so gently that it cannot be told
    /// any more, most likely drives forwards; 0 only while the next seconds may still tell.
    int  likely() const { return way_ != 0 ? way_ : open_ ? 0 : 1; }

    static constexpr double kMostBack = 4;          ///< Nobody drives backwards faster [m/s]

private:
    void begin(Time t, double speed, const D3& rest, bool rough);
    D3     rest_;                                   ///< What the accelerometer would show without the driving
    bool   open_ = false;                           ///< Adding up
    bool   rough_ = false;                          ///< rest_ comes from "down" and not from standing
    bool   slow_ = false;
    Time   from_ = 0;
    double speed_ = 0;                              ///< Along the nose since from_ [m/s]
    double size_ = kGravity;                        ///< Of gravity as this accelerometer shows it
    int    way_ = 0;
};

} // namespace miles::offroad

#endif
