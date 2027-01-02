#ifndef MILES_OFFROAD_ATTITUDE_HPP
#define MILES_OFFROAD_ATTITUDE_HPP

/// @file attitude.hpp
/// @brief Which way is down, seen from the phone, and how far it has turned: from gyroscope and accelerometer alone.

#include "offroad/rolling.hpp"
#include <array>

namespace miles::offroad {

/// Spread and mean of both sensors in pieces of 0.1 s. Tells a standing car from a driving one.
class Calm {
public:
    void reset() { *this = Calm(); }
    void accel(const D3& v) { now_.add(0, v); }
    void gyro(const D3& v)  { now_.add(3, v); }
    /// Call with the time of each sample. True when a piece was finished: then the answers below are new.
    bool step(Time t, bool has_gyro);
    bool   calm() const { return calm_; }           ///< 0.5 s long hardly any shaking and no turning that changes
    double calmFor() const { return calm_for_; }    ///< [s]
    /// Means over the last `seconds` (at most 1 s).
    D3     force(double seconds) const { return mean(0, seconds); }
    D3     rate(double seconds) const { return mean(3, seconds); }
    double shaking() const { return shaking_; }     ///< Spread of the vertical acceleration over 0.5 s [m/s²]

private:
    struct Piece {
        double sum[6] = {}, squares[6] = {};
        int    n[2] = {};
        void add(int at, const D3& v) {
            const double w[3] = {v.x, v.y, v.z};
            for (int i = 0; i < 3; ++i) { sum[at + i] += w[i]; squares[at + i] += w[i] * w[i]; }
            ++n[at / 3];
        }
    };
    D3     mean(int at, double seconds) const;
    double spread(int at, int from, int to) const;  ///< Of the channels from..to together
    std::array<Piece, 10> last_{};
    int    count_ = 0, next_ = 0;
    Piece  now_;
    Time   began_ = -1e18;
    bool   calm_ = false;
    double calm_for_ = 0, shaking_ = 0;
};

/**
 * Turns two fixed directions with the gyroscope: down, and a horizontal one that was straight ahead at the start. Down is pulled
 * slowly to what the accelerometer shows after the driving itself (gaining speed, bends) was taken away. It works at every angle.
 */
class Attitude {
public:
    void reset();
    void setOffset(const D3& offset);                           ///< Of the gyroscope, from the last drive
    void accel(Time t, const D3& force);
    void gyro(Time t, const D3& rate);
    void gps(const GpsFix& fix);
    void slam(Time t, const D3& down, double sigma);
    void setForward(const D3& forward) { forward_ = forward; }  ///< Driving direction in the axes of the phone
    void setRolling(int way) { rolling_.told(way); }            ///< As rolls(), from somebody who knows the direction of the nose

    bool   known() const { return known_; }
    bool   turns() const { return last_gyro_ > -1e17; }         ///< There is a gyroscope
    Time   time() const { return t_; }
    Time   began() const { return began_; }                     ///< Since then nothing was missing
    D3     down() const { return down_; }
    D3     shown() const { return shown_; }                     ///< Down smoothed over 0.3 s
    D3     level() const { return ahead_; }                     ///< The horizontal direction that was ahead at the start
    D3     rate() const { return rate_; }
    D3     offset() const { return offset_; }
    bool   offsetKnown() const { return offset_known_; }
    double sigma() const;                                       ///< Of down [rad]
    bool   standing() const { return standing_; }
    double stoodFor() const { return standing_ ? calm_.calmFor() : 0; }
    int    rolls() const { return standing_ ? 0 : rolling_.way(); }        ///< 1 forwards, -1 backwards, 0 nobody knows
    const Calm& calm() const { return calm_; }

private:
    void step(Time t, double dt);
    void forget(Time t);                                        ///< Down may be anywhere: as at the beginning
    void pull(const D3& towards, double part);                  ///< Turns everything by this part of the way to another "down"
    D3   ownMotion() const;                                     ///< Acceleration of the car itself, axes of the phone
    bool hasSpeed() const;                                      ///< Known well enough, with its sign, to take the driving away
    bool settled() const;                                       ///< Down can no longer be what one braking or one bend at the beginning made of it
    void tidy();

    D3   down_{0, 0, 1}, ahead_{1, 0, 0}, shown_{0, 0, 1}, forward_{1, 0, 0};
    D3   force_, rate_, last_rate_, offset_;
    Time t_ = -1e18, last_gyro_ = -1e18, last_accel_ = -1e18, began_ = -1e18, last_slam_ = -1e18;
    double slam_sigma_ = 1;
    bool known_ = false, standing_ = false, offset_known_ = false;
    struct Speed { Time t = -1e18; double v = 0, gain = 0; } speed_;
    Time first_ = -1e18;                                        ///< Before it nothing was known
    Time told_ = -1e18;                                         ///< Since then speed and gain are known
    bool stood_ = false;                                        ///< Since first_
    Rolling rolling_;
    struct Past { Time t = -1e18; D3 down; };
    std::array<Past, 64> past_{};                               ///< Of the last 0.6 s: a pose from a picture is always older than the newest sample
    size_t past_at_ = 0;
    Calm   calm_;
};

} // namespace miles::offroad

#endif
