#ifndef MILES_VISION_ROAD_USER_HPP
#define MILES_VISION_ROAD_USER_HPP

#include "miles/types.hpp"
#include <array>

namespace miles {

/// How much worse than usual the box of a detection is: the less sure the detector
/// was, the more it wanders, above all in the dark.
float boxDoubt(float score);

/// A detection as sight lines (see sight_line.hpp), with what can be used of it.
struct Sighting {
    enum Edge : uint8_t {
        CLEAR,
        COVERED,                           ///< Something stands in front: the detector had to guess
        CUT                                ///< The picture ends here
    };

    Detection detection;
    float left = 0, right = 0;             ///< Sideways, per metre ahead
    float top = 0, bottom = 0;             ///< Downwards, per metre ahead
    float noise = 0;                       ///< Of each edge, one standard deviation
    bool  low = false;                     ///< Too low for a vehicle that close
    Edge  left_edge = CLEAR, right_edge = CLEAR, top_edge = CLEAR, bottom_edge = CLEAR;
    bool  widthSeen() const { return left_edge != CUT && right_edge != CUT; }
    bool  heightSeen() const { return top_edge != CUT && bottom_edge != CUT; }
    bool  whole() const { return left_edge == CLEAR && right_edge == CLEAR && top_edge == CLEAR && bottom_edge == CLEAR; }
};

/// What does not depend on the single road user.
struct Conditions {
    float camera_height = 1.25f;
    float pitch_sigma = 0.0055f;                 ///< Trust in the calibrated pitch, hills included [rad]
    float speed = 0, accel = 0, yaw_rate = 0;    ///< Own car; 0 where unknown
    bool  speed_known = false;
};

/**
 * One road user: where it is, how it moves and how sure that is.
 *
 * The filter works with the logarithm of the distance. In that form a picture
 * measures sums and differences: width in the picture = size - distance, growth
 * = closing speed / distance. So the time to contact follows from growth alone,
 * right even while the true size is still unknown, and the uncertainty of the
 * size carries over to the distance by itself. The size of this vehicle is part
 * of the state: it starts with what is usual for its kind and is learned while
 * the point where the wheels touch the road tells the distance well.
 *
 * Boxes are wrong in two ways: a little in every picture, and slowly, over about a
 * second, when the detector frames more or less of the vehicle. The slow part looks
 * like movement, so it has states of its own. A box that suddenly has another size
 * frames something else: it is not taken for movement, and if it stays, all begins anew.
 * How much the boxes of a vehicle jump is learned while following it: the more, the
 * longer it takes until its movement counts as known.
 */
class RoadUser {
public:
    RoadUser(uint32_t id, Time t, const Sighting& s, const Conditions& around);

    void predict(Time t, const Conditions& around);
    void measure(const Sighting& s, const Conditions& around);
    void miss() { score_ *= 0.8f; }                     ///< Not found in this picture

    /// How badly a sighting fits, 0 = perfectly. Infinite if it cannot be this one.
    float mismatch(const Sighting& s) const;

    /// Edges expected at the time of the last predict().
    Sighting expected() const;

    float x() const;                       ///< Distance from the lens [m]
    float y() const { return x() * bearing_; }          ///< Right of the lens [m]
    float vx() const { return x() * static_cast<float>(z_[RATE]); }
    float vy(float yaw_rate) const;        ///< In the frame of the own car, which turns with that rate
    float ax() const { return x() * push_; }
    float width() const;                   ///< Of the side that is seen [m]
    float height() const;
    float length() const;                  ///< Usual one, away from us [m]
    float sigmaX() const;                  ///< [m]
    float sigmaVx() const;
    float sigmaRate() const;               ///< Of speed / distance, whatever the true size is [1/s]
    float sigmaY() const;
    float sigmaVy() const;
    /// Size and ground contact lead to the same distance.
    bool  cuesAgree() const;
    /// They differ no more than a hilly road or an unusual size explains.
    bool  possible() const;
    bool  turned() const { return turned_; }            ///< Seen from the side

    uint32_t id() const { return id_; }
    ObjClass cls() const { return cls_; }
    float    score() const { return score_; }
    Time     born() const { return born_; }
    Time     begun() const { return begun_; }           ///< Since then all boxes belong together,
    int      looks() const { return looks_; }           ///< and there were this many
    Time     lastSeen() const { return seen_; }
    Time     lastSized() const { return sized_; }      ///< Seen well enough to tell its distance
    int      hits() const { return hits_; }
    bool     atBorder() const { return at_border_; }    ///< Was leaving the picture when last seen
    int      cutSide() const { return cut_side_; }      ///< The picture ended at its left side: -1, at its right side: 1
    const Box& box() const { return box_; }

private:
    enum State { DIST, RATE, PUSH, WIDTH, HEIGHT, GROUND, SEAT, WIDE_ERROR, TALL_ERROR, N };
    enum Cue { WIDE, TALL, LOW, CUES };    ///< What a box tells about the distance: its width, its height, its lower edge
    using Row = std::array<double, N>;
    struct Clue {
        bool   seen = false, complete = false;
        double off = 0, noise = 0;         ///< Against what was expected, and the variance of that
        Row    h{};                        ///< How it changes with the state
    };
    using Told = std::array<Clue, CUES>;

    double lens() const;
    double groundVariance() const;
    void   begin(const Sighting& s, const Conditions& around);
    void   resize(const Sighting& s);
    void   vote(const Sighting& s);
    double spread(const Row& h, double variance) const;
    Told   tell(const Sighting& s) const;
    bool   alone(const Told& told, Cue c, double share) const;
    double misfit(const Row& h, double innovation, double variance) const;
    void   correct(const Row& h, double innovation, double variance);
    bool   judgeShape(const Sighting& s, const Conditions& around);
    void   rear(const Sighting& s, float& lo, float& hi) const;
    bool   measureRange(const Sighting& s);
    void   measureSide(const Sighting& s);
    float  depthShare() const;             ///< Distance of the near end / of the far end

    uint32_t id_;
    Time born_, begun_, seen_, sized_, now_;
    int  hits_ = 0;
    int  looks_ = 0, strange_ = 0;         ///< Boxes since `begun_`, and those in a row that did not fit
    int  turning_ = 0;                     ///< Boxes in a row that show the other side
    std::array<double, CUES> lean_{};      ///< Lately the cues said closer (+) or further away (-) than expected, in sigmas
    std::array<int, CUES> jumped_{};       ///< Boxes in a row of which only this size had jumped
    double unrest_ = 1;                    ///< How much more than usual its boxes jump, variance
    ObjClass cls_;
    float camera_height_, pitch_sigma_;
    float score_ = 0;
    std::array<float, static_cast<size_t>(ObjClass::COUNT)> votes_{};
    bool turned_ = false, at_border_ = false, dark_ = false;
    int  cut_side_ = 0;
    Box  box_;

    /// ln distance, relative speed / distance, own acceleration of the object /
    /// distance, ln width, ln height, tilt of the ground below it against our pose,
    /// height of its lower edge over the road beyond the usual [m], slow errors of width and height of the box, as shares.
    std::array<double, N> z_{};
    std::array<Row, N>    p_{};
    float push_ = 0;                       ///< Relative acceleration / distance
    double lost_width_ = 0, lost_height_ = 0;          ///< What the last box lacks, in the picture
    /// How the last box differed from the model, for finding it again: its lower
    /// edge, and its size as a share of the true one.
    float seat_ = 0, wide_share_ = 1, tall_share_ = 1;

    /// Sideways position and speed, both / distance, with covariance.
    float bearing_ = 0, drift_ = 0;
    float pbb_ = 0, pbd_ = 0, pdd_ = 0;
};

} // namespace miles

#endif
