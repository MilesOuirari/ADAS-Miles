#ifndef MILES_OFFROAD_WAY_POINTS_HPP
#define MILES_OFFROAD_WAY_POINTS_HPP

/// @file way_points.hpp
/// @brief The recorded way as points that each know the one before, and the shortest safe way back along them.

#include "miles/way_back.hpp"
#include "offroad/vec.hpp"
#include <vector>

namespace miles::offroad {

/// A recorded place with what the way back needs to know about it.
struct Mark {
    WayPoint p;
    float    driven = 0;                            ///< Meter reading of the car when it was there [m]
    float    fix = kInf;                            ///< How well GPS knew the place, along one axis [m]; infinite = without GPS
    bool     alone = false;                         ///< Recorded by GPS alone: SLAM did not run
    bool     torn = false;                          ///< Nobody knew the place for a while before it
    int32_t  before = -1;                           ///< The point that leads back from here, -1 = the start. Mostly the one before in the list
};

/// How far two recorded places may be off against each other, along one axis [m]: odometry for short ways, GPS for long ones.
double apart(float driven_a, float fix_a, bool alone_a, float driven_b, float fix_b, bool alone_b);

/// GPS was gone, SLAM went on with its drift, and now GPS says where the car really is: that is so far from where it was believed to be.
struct Return {
    bool    known = false;
    double  x = 0, y = 0;                           ///< [m]
    double  gps = 0;                                ///< How well GPS knows it, along one axis [m]
    int32_t mark = -1;                              ///< Point next to the car at that moment
};

/// The way back: a chain from the start to where the driver turned round, without the detours that lead back to the same place.
class Route {
public:
    struct Node {
        double x = 0, y = 0, along = 0;             ///< Way axes, from the start [m]
        float  driven = 0, fix = kInf;
        bool   alone = false;
        bool   gap = false;                         ///< Nothing was recorded between the node before and this one
        bool   estimated = false;                   ///< Recorded without GPS, and not yet laid between two places that GPS knew
        float  bent_x = 0, bent_y = 0;              ///< So far from the recorded point [m]
    };
    struct Spot {
        double along = 0, x = 0, y = 0;
        double aside = 0;                           ///< Of the asking place, positive = the way lies to the right when driving BACK [m]
        double away = 1e18;                         ///< Distance to it [m]
        double back = 0;                            ///< Direction of the way there when driving back, clockwise from x [rad]
        size_t leg = 0;
        bool   in_gap = false;
    };

    /// Parts recorded without GPS between two places that GPS knew are laid between them: the offset at the end is spread over them as the
    /// uncertainty grew. The recorded points themselves stay as they are.
    void build(const std::vector<Mark>& marks, int32_t end, const Return& back = {});
    /// The same for the last part, when GPS comes back on the way back. `along` moves with the way.
    void bend(const Return& back, double& along);
    void clear() { nodes_.clear(); }
    bool empty() const { return nodes_.size() < 2; }
    double length() const { return nodes_.empty() ? 0 : nodes_.back().along; }
    const std::vector<Node>& nodes() const { return nodes_; }

    /// Nearest place between two distances from the start. `expected`: where it should be; farther from that only if it fits much better.
    /// `heading`: where the car drives, if known. Of two legs of a hairpin it is on the one that leads back in that direction.
    Spot nearest(double x, double y, double from, double to, double expected, double heading = NAN) const;
    Spot nearest(double x, double y) const;         ///< Of all
    Spot at(double along) const;
    /// Next bend of more than 30 degrees on the way back from `along`: its turning, clockwise, and how far it is. False: none within 150 m.
    bool bend(double along, double& turn, double& in) const;
    /// A place to steer for on the way back from `from`: `to`, or the far end of a gap that begins before it.
    double overGap(double from, double to) const;
    int32_t markAt(double along) const;             ///< The recorded point next to it
    std::vector<uint32_t> points() const;           ///< The recorded points it is made of, from the start

private:
    size_t legAt(double along) const;
    Spot   onLeg(size_t leg, double x, double y) const;
    std::vector<Node> nodes_;
    std::vector<int32_t> mark_;                     ///< Point of each node
};

} // namespace miles::offroad

#endif
