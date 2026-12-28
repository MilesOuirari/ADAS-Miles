#ifndef MILES_ROAD_MOUNT_WATCH_HPP
#define MILES_ROAD_MOUNT_WATCH_HPP

#include "miles/motion.hpp"
#include <array>

namespace miles::motion {

/**
 * Notices from the inertial sensors alone that the phone was turned in its holder.
 *
 * A car that turns with the rate w at the speed v is pushed by v * w, to the side
 * in a bend and upwards in a dip. What the gyroscope shows beyond that is a turn
 * of the camera against the direction of travel. On the road this angle only
 * trembles by some tenths of a degree; when the phone slips it makes a step and
 * stays there. Roll has no such counterpart, so there only the quickness counts:
 * roads bank slowly and the body of the car swings back.
 */
class MountWatch {
public:
    /// One inertial sample. Turn rates have the signs of the angles in CameraPose [rad/s].
    struct Input {
        double pitch_rate = 0, yaw_rate = 0, roll_rate = 0;
        double push_up = 0, push_right = 0, accel = 0;   ///< Acceleration of the car [m/s²]
        double blow = 0;                                 ///< Part of it that is so large that sensors may have cut it off [m/s²]
        double speed = 0;
        bool   standing = false;
        bool   sure = true;                              ///< Speed and attitude are known well
    };
    /// Angles in the order pitch, yaw, roll [rad].
    struct Turn {
        Time   t = 0;                                    ///< Middle of the turn
        MountTurn::Kind kind = MountTurn::Kind::MAYBE;
        double angle[3] = {}, sigma[3] = {};
        double score = 0;                                ///< Size compared with what a road can do, 1 = more than any
        bool   odd = false;                              ///< Large enough to let the camera check it
    };

    void reset() { *this = MountWatch(); }
    void sample(Time t, double dt, const Input& in);
    /// Call about ten times per second. True once per turn, about a second after it.
    bool found(Turn& out);
    /// The car stood during the last two seconds and the phone was tipped: gravity now looks like a push.
    bool tipped() const;
    bool holding() const { return held_; }               ///< Between HELD and what follows it
    /// Somebody moves the phone and has turned it so far that nothing is left of the old position.
    bool farAway() const;

private:
    static constexpr double kPeriod = 0.02;              ///< Of the stored angles [s]
    static constexpr int    kSize = 192;
    struct Entry { double angle[3] = {}, gyro[3] = {}, speed = 0, turning = 0, accel = 0, pushed = 0, bend = 0, blows = 0; bool standing = false; };

    const Entry& back(int i) const { return ring_[static_cast<size_t>((head_ + 2 * kSize - 1 - i) % kSize)]; }
    Entry&       back(int i) { return ring_[static_cast<size_t>((head_ + 2 * kSize - 1 - i) % kSize)]; }
    Turn compare(int gap) const;
    void forget(const Turn& turn, int gap, int ago);
    bool tooFast() const;
    bool settled(Turn& out);

    std::array<Entry, kSize> ring_{};
    int    head_ = 0, count_ = 0;
    double angle_[3] = {}, drift_[3] = {};               ///< Sum of the rates; what the sensors invent [rad/s]
    double rate_[3][2] = {}, noise_[3] = {};             ///< The last two rates [rad/s]; how fast noise turns the angles [rad²/s]
    double gyro_[3] = {};                                ///< Sum of what the gyroscope alone shows
    double accel_ = 0, right_ = 0, bend_ = 0;            ///< Smoothed, for the lean of the body
    double blows_ = 0;                                   ///< Sum [m/s]
    Entry  last_;
    double since_ = 0;                                   ///< Time since the last entry [s]
    double unsure_ = 0;                                  ///< Time until the window contains only good samples [s]
    Time   now_ = 0;
    Turn   best_;
    int    best_gap_ = 0, ago_ = 0;                      ///< Entries between before and after; since then
    double quiet_ = 0;                                   ///< Until weak signs are reported again [s]
    bool   held_ = false;                                ///< Somebody moves the phone
    double held_for_ = 0, level_[3] = {};                ///< Since when [s]; the angles before
};

} // namespace miles::motion

#endif
