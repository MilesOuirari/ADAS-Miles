#ifndef MILES_VISION_HEADING_HPP
#define MILES_VISION_HEADING_HPP

#include "road_user.hpp"
#include "sight_line.hpp"

namespace miles {

/**
 * Which way a road user faces, from two sources: where it moves, which is good for everything
 * that drives, and what the network sees, which is good for everything that stands.
 *
 * Both can be ambiguous: a standing car has no direction of movement, a parked one looks almost
 * the same from the front and from behind. So all directions keep a probability. An answer is given
 * when most of it lies together, and it is kept until another direction is just as clear: the
 * heading never jumps back and forth and never passes through the directions in between.
 */
class Heading {
public:
    Heading() { p_.fill(1.0f / kBins); }

    /// A new picture. `turned`: how far our own car has turned since the last call [rad]; `seen`: null
    /// if it was not found in this picture.
    void update(float dt, float turned, const RoadUser& user, const Conditions& around, const Sighting* seen);

    float angle() const;                   ///< In the vehicle frame, clockwise, 0 = same as ours [rad]
    float sigma() const { return known_ ? sigma_ : kInf; }

    /// Whole vehicle standing on the road, seen from the point (x, y) of its track. Its corners fill the
    /// box in the picture. `pose_height`: of the lens; `pitch_sigma`: how well the ground below it is known.
    Track::Body body(const RoadUser& user, float pose_height, float pitch_sigma) const;

private:
    static constexpr int kBins = 72;
    using Share = std::array<float, kBins>;

    void moved(const RoadUser& user, const Conditions& around, float dt);
    void faced(const Detection& d, float bearing);
    void multiply(Share& log_likelihood, float weight);
    void judge();

    Share p_;                              ///< Of the directions on the road, which do not turn with us, as the network saw them
    Share way_{};                          ///< Logarithms: how well they explain the movement of the last moments
    float own_ = 0;                        ///< Our direction there
    float held_ = 0, sigma_ = kInf;        ///< The answer, on the road
    bool  known_ = false, person_ = false;
    float since_look_ = 1;                 ///< Last direction from the network [s]
    float size_[3] = {0, 0, 0}, sizes_ = 0;                       ///< Length, width, height from the network and how many
};

} // namespace miles

#endif
