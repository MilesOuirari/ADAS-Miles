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
 * the same from the front and from behind. So all directions keep a probability, and there are two
 * questions: how it stands, and which end is the front. Each gets an answer when most of the probability
 * speaks for it, and keeps it until another one is just as clear: the heading never jumps back and forth
 * and never passes through the directions in between. In the dark the network answers only the first
 * question; the second one is left to the movement, which is measured worse then and must be surer.
 */
class Heading {
public:
    Heading() { p_.fill(1.0f / kBins); }

    /// A new picture. `turned`: how far our own car has turned since the last call [rad]; `seen`: null
    /// if it was not found in this picture.
    void update(float dt, float turned, const RoadUser& user, const Conditions& around, const Sighting* seen);

    float angle() const;                   ///< In the vehicle frame, clockwise, 0 = same as ours [rad]
    /// Infinite: nothing known. A quarter turn: angle() tells how it stands, front and rear may be the other way round.
    float sigma() const { return known_ ? sigma_ : kInf; }

    /// Whole vehicle standing on the road, seen from the point (x, y) of its track. Its corners fill the
    /// box in the picture. `pose_height`: of the lens; `pitch_sigma`: how well the ground below it is known.
    Track::Body body(const RoadUser& user, float pose_height, float pitch_sigma) const;

private:
    static constexpr int kBins = 72;
    using Share = std::array<float, kBins>;

    class Growth {
    public:
        void  add(float dt, float value);  ///< `dt`: since the last one [s]
        float rate() const;                ///< [1/s]
    private:
        float count_ = 0, sum_ = 0, time_ = 0, square_ = 0, product_ = 0;
    };

    void moved(const RoadUser& user, const Conditions& around, float dt);
    void faced(const Detection& d, float bearing);
    void multiply(Share& log_likelihood, float weight);
    void judge();

    Share p_;                              ///< Of the directions on the road, which do not turn with us, as the network saw them
    Share way_{};                          ///< Logarithms: how well they explain the movement of the last moments
    float own_ = 0;                        ///< Our direction there
    float held_ = 0, sigma_ = kInf;        ///< The answer, on the road
    bool  known_ = false, front_ = false;         ///< How it stands, and which end is the front
    bool  person_ = false, dark_ = false;
    Growth growth_;                        ///< Of its height in the picture beyond what the tracker's speed explains, as logarithms
    float tracked_ = 0, since_height_ = 0; ///< What that speed made of it so far; last height [s]
    float since_look_ = 1;                 ///< Last direction from the network [s]
    float size_[3] = {0, 0, 0}, sizes_ = 0;                       ///< Length, width, height from the network and how many
};

} // namespace miles

#endif
