#ifndef MILES_OFFROAD_WAY_GUIDE_HPP
#define MILES_OFFROAD_WAY_GUIDE_HPP

/// @file way_guide.hpp
/// @brief Where on the recorded way the car is while it drives back, and where the arrow points.

#include "offroad/way_points.hpp"
#include <deque>

namespace miles::offroad {

/// The arrow may be this much off, and a direction that is more uncertain is shown to nobody [rad].
constexpr double kMostUnsure = 0.44;

/// The car now, in way axes.
struct Here {
    bool   known = false;
    double x = 0, y = 0, down = 0, heading = 0;     ///< Heading of the nose, clockwise from x
    double heading_sigma = kPi;
    double gps = 1e9;                               ///< How well GPS knows the place, along one axis [m]
    bool   alone = false;                           ///< By GPS alone: nothing is known about short distances
    double lost_at = -1, lost = 0;                  ///< Places recorded before this meter reading are off by so much more [m]
    double driven = 0, speed = 0;                   ///< [m], [m/s]
    bool   estimated = true;                        ///< No good fix for 3 s
};

/// The point where the way back begins, for a way that ends at `end`. A driver who turned round in a half circle before he asked has
/// recorded that too, and nobody wants to be led back round it: then it is the place beside the car where the way already leads
/// where the nose points.
int32_t withoutTurning(const std::vector<Mark>& marks, int32_t end, const Here& car);

class Guide {
public:
    void begin(const std::vector<Mark>& marks, int32_t end, const Return& back = {});
    void end() { *this = Guide(); }
    bool running() const { return running_; }
    /// After every change of the place, in order. `back`: GPS has just come back.
    void follow(const Here& raw, const Return& back = {});
    WayGuide guide(const Here& raw) const;
    /// The place after it was held against the way.
    Here   held(const Here& raw) const;
    /// The same against the points as they were recorded, for drawing.
    Here   drawn(const Here& raw) const;
    /// Recorded point where the car left the way or is now; -1 = it is not on it.
    int32_t markHere() const;
    const Route& route() const { return route_; }
    bool   tooShort() const;                        ///< No way yet that one could go back on
    bool   beside() const { return found_ && beside_; }
    double away() const { return found_ ? spot_.away : 0; }             ///< From the way [m]
    int32_t markNear() const { return found_ && !route_.empty() ? route_.markAt(spot_.along) : -1; }         ///< Recorded point nearest to the car

private:
    double sigmaAt(const Here& h, const Route::Node& n) const;
    Route::Spot find(const Here& h, double driven) const;
    void   hold(const Here& h, const Route::Spot& s, double moved);         ///< Pulls the car across onto the way
    bool   matched(const Here& h) const { return match_ >= kMatch && h.driven - matched_at_ < 15; }
    void   aim(const Here& h, const Route::Spot& s, WayGuide& g) const;

    static constexpr double kMatch = 30;            ///< Along the way for so long: it is the way [m]

    Route  route_;
    bool   running_ = false, found_ = false, beside_ = false, unsure_ = false, arrived_ = false;
    Route::Spot spot_;
    double driven_ = 0, x_ = 0, y_ = 0;             ///< Meter reading and raw place at spot_
    bool   estimated_ = true;
    double aside_way_ = 0;                          ///< Driven beside the way [m]
    Flat   pull_;                                   ///< Raw place -> place held against the way
    double match_ = 0, matched_at_ = -1e9, next_pull_ = 0;
    struct Step { double driven, x, y, along; };
    std::deque<Step> steps_;                        ///< Of the last 10 m
    struct Pulled { double driven, shift, turn; };
    std::deque<Pulled> pulled_;                     ///< Of the last 100 m
};

} // namespace miles::offroad

#endif
