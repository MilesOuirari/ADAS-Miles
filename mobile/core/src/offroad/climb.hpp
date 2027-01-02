#ifndef MILES_OFFROAD_CLIMB_HPP
#define MILES_OFFROAD_CLIMB_HPP

/// @file climb.hpp
/// @brief Height against the start: the barometer feels every metre but follows the weather, GPS the other way round.

#include "vec.hpp"

namespace miles::offroad {

class Climb {
public:
    /// `up`: what was climbed already, if a way goes on.
    void restart(double up = 0) { *this = Climb(); before_ = std::isfinite(up) ? up : 0; }

    void pressure(Time t, double hpa) {
        if (!std::isfinite(t) || !(hpa > 300 && hpa < 1100)) return;
        const double up = 44330 * (1 - std::pow(hpa / 1013.25, 0.190295)), dt = t - air_t_;
        if (!air_known_ || dt < 0 || dt > kPause) {
            // After a pause or with a clock set back: what was climbed stays, only changes from here on count.
            if (air_known_) zero_ += up - air_; else { zero_ = up; first_ = t; }
            air_ = up;
            air_known_ = true;
        } else air_ += share(dt, kSmooth) * (up - air_);
        air_t_ = t;
        if (t - first_ < kBegin && t >= first_) zero_ += 0.05 * (air_ - zero_);
    }
    void gps(const GpsFix& f) {
        if (!usable(f) || !f.has_altitude || !std::isfinite(f.altitude) || accuracyOf(f) > 30) return;
        const double up = static_cast<double>(f.altitude);
        if (!gps_known_) { gps_known_ = true; gps_first_ = gps_t_ = f.t; gps_ = gps_zero_ = up; rest_ = up - air_; rest_zero_ = rest_; return; }
        const double dt = std::clamp(f.t - gps_t_, 0.0, 10.0), since = f.t - gps_first_;
        gps_t_ = f.t;
        gps_ += share(dt, 10) * (up - gps_);
        if (since < 10) gps_zero_ = gps_;
        if (!air_known_) return;
        // The mean of the first minutes is the start, then it may only follow as slowly as the weather.
        rest_ += share(dt, std::clamp(since, 5.0, kWeather)) * (up - air_ - rest_);
        if (since < kSettle) rest_zero_ = rest_;
    }
    /// False: neither of them has said anything yet.
    bool known() const { return air_known_ || gps_known_; }
    double up() const { return before_ + since(); }

private:
    double since() const { return air_known_ ? air_ - zero_ + (gps_known_ ? rest_ - rest_zero_ : 0) : gps_ - gps_zero_; }

    static constexpr double kSmooth = 1, kBegin = 3, kPause = 30, kWeather = 1800, kSettle = 180;       ///< [s]
    bool   air_known_ = false, gps_known_ = false;
    Time   air_t_ = 0, first_ = 0, gps_t_ = 0, gps_first_ = 0;
    double air_ = 0, zero_ = 0;                     ///< Height by the pressure, and at the start [m]
    double gps_ = 0, gps_zero_ = 0;                 ///< [m]
    double rest_ = 0, rest_zero_ = 0;               ///< GPS minus barometer [m]
    double before_ = 0;                             ///< [m]
};

} // namespace miles::offroad

#endif
