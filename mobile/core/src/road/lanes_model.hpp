#ifndef MILES_ROAD_LANES_MODEL_HPP
#define MILES_ROAD_LANES_MODEL_HPP

#include "lanes_marks.hpp"

namespace miles {
namespace lanes {

/// Course of the road relative to the car, common to all its lines:
/// y(x) = c0 of the line + heading x + bend x² + twist x³.
struct Shape {
    float heading = 0, bend = 0, twist = 0;
    float tilt = 0;                   ///< Momentary error of the pitch angle, added to Mark::theta
};

/// What the car's own movement says about the road.
struct Course {
    float curvature = 0;              ///< [1/m]
    float heading_sigma = 0.08f;      ///< The road runs straight ahead within this angle [rad]
};

struct Line {
    bool  used = false;
    float c0 = 0;                     ///< Position beside the camera [m]
    float sigma = 0;                  ///< Of c0 [m]
    float sigma_far = 0;              ///< Of the position 25 m ahead [m]
    float cover = 0;                  ///< Share of the visible length with marks, smoothed over the last metres
    float cover_near = 0;             ///< The same close to the car, smoothed longer
    float cover_now = 0;              ///< The same close to the car, hardly smoothed
    float chance = 0;                 ///< Cover to be expected from random marks nearby
    float proof = 0;                  ///< 0..1, grows while the line is seen
    float metres = 0;                 ///< Driven while the line was followed
    float x_begin = 0, x_end = 0;     ///< Seen in this picture [m]
    int   hits = 0;                   ///< Rows with a mark in this picture
};

/**
 * Follows all lines of the road together with an extended Kalman filter.
 * The lines are parallel, so every one of them helps to find course and tilt.
 */
class LaneModel {
public:
    static constexpr int kShape = 4, kLines = 8, kStates = kShape + kLines;

    void reset();
    bool active() const { return active_; }

    /// Searches the picture without knowledge from earlier ones.
    bool search(const MarkScanner& scan, float height, const Course& course);
    /// How sharply the marks of this picture gather in believable lines; for comparing two models.
    float score(const MarkScanner& scan, float height, const Course& course) const;
    /// Own movement since the last picture: `ahead` metres, `turn` radians to the right.
    void predict(float ahead, float turn, float dt, const Course& course);
    /// `news` is 0..1: small if the picture shows the same road as the last one.
    void update(const MarkScanner& scan, float height, float news);
    /// The camera pose in use changed.
    void rebase(float height_ratio, float pitch_change, float yaw_change);

    const Shape& shape() const { return shape_; }
    const Line&  line(int i) const { return lines_[i]; }

    /// Vanishing point of this picture alone, without knowledge from earlier ones:
    /// heading and tilt with their standard deviations.
    bool meet(float& heading, float& tilt, float& sigma_heading, float& sigma_tilt) const;

private:
    struct Used { float a, theta, noise; int line; };   ///< Mark that belongs to a line
    struct Hits { uint8_t on = 0, left = 0, right = 0; };   ///< Marks of a row on and beside the lines, one bit each

    float  predictA(const Shape& s, float c0, float theta, float height) const;
    void   removeLine(int i);
    int    addLine(float c0, float sigma);
    void   judge(const MarkScanner& scan, float height, float news);
    void   findNewLines(const MarkScanner& scan, float height);

    bool  active_ = false;
    Shape shape_;
    Line  lines_[kLines];
    double cov_[kStates][kStates] = {};
    float height_ = 1.25f, moved_ = 0, dt_ = 0;
    float own_bend_ = 0, own_bend_sigma_ = 1, heading_sigma_ = 1;    ///< Expected from the own movement
    std::vector<Used> used_;
    std::vector<Hits> hits_;          ///< One for each row of the picture
};

} // namespace lanes
} // namespace miles

#endif
