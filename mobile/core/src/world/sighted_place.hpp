#ifndef MILES_WORLD_SIGHTED_PLACE_HPP
#define MILES_WORLD_SIGHTED_PLACE_HPP

#include "ground_field.hpp"
#include <array>

namespace miles {
namespace world {

/**
 * Where something small stands, found from directions, sizes and foot points of several looks.
 * One look tells the direction well and the distance badly. Driving on gives other directions,
 * and where they cross is the place. A direction is entered as "it lies on this line", which stays
 * right however wrong the first guess of the distance was.
 */
class SightedPlace {
public:
    /// First seen from `car` in direction `right`, `down` (per metre ahead), about `range` metres ahead.
    SightedPlace(const Place& car, float lens, float right, float down, float range, float range_sigma);

    /// How badly a direction fits: differences in standard deviations, squared and summed. Without `down` if it is NaN.
    float misfit(const Place& car, float lens, float right, float down, float angle_sigma) const;
    void  direction(const Place& car, float lens, float right, float down, float angle_sigma);
    void  distance(const Place& car, float range, float sigma);           ///< Ahead of the lens [m]

    double u() const { return s_[0]; }
    double v() const { return s_[1]; }
    float  z() const { return static_cast<float>(s_[2]); }                ///< Above the road
    float  sigma() const;                                                 ///< Of the place on the road, worst direction [m]
    float  sigmaAhead(const Place& car, float& ahead) const;              ///< Of the distance ahead of the car [m]

private:
    using Row = std::array<double, 3>;
    /// A line of sight as two conditions `row * state = value`: across it on the road, and its height.
    struct Line { Row across, height; double across_value, height_value, across_sigma, height_sigma; };
    Line   line(const Place& car, float lens, float right, float down, float angle_sigma) const;
    double variance(const Row& h) const;
    double miss(const Row& h, double value) const { return value - h[0] * s_[0] - h[1] * s_[1] - h[2] * s_[2]; }
    void   correct(const Row& h, double miss, double sigma);

    std::array<double, 3> s_{};                                           ///< u, v on the map, height
    std::array<Row, 3>    p_{};
};

} // namespace world
} // namespace miles

#endif
