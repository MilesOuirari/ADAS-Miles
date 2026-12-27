#ifndef MILES_ROAD_LANES_MARKS_HPP
#define MILES_ROAD_LANES_MARKS_HPP

#include "miles/types.hpp"
#include <vector>

namespace miles {
namespace lanes {

/// Rotation between camera rays (1, right, down) and road axes (forward, right, down).
struct CameraAxes {
    float m[3][3];                    ///< Camera to road

    CameraAxes(const CameraPose& pose, float pitch_offset);
    Vec3 toRoad(float p, float q) const;
    /// False for directions behind the camera.
    bool toCamera(const Vec3& road, float& p, float& q) const;
};

/// Pitch and yaw for which straight ahead is seen in the direction (p, q).
void aimAt(float p, float q, float roll, float& pitch, float& yaw);

/// Middle of a bright stripe in one picture row.
struct Mark {
    float a = 0;                      ///< Direction: right / forward in road axes
    float theta = 0;                  ///< Direction: down / forward in road axes
    float slope = 0;                  ///< da/dtheta of the stripe it belongs to
    float slope_sigma = 10;           ///< One standard deviation; large when alone
    float weight = 0;                 ///< 0..1, higher when neighbouring rows agree
    int   row = 0;                    ///< Counted from the nearest scanned row
    int   chain = 0;                  ///< Marks of one stripe share this number
};

/// Straight piece of a stripe in the picture, in camera directions: p(q) = p_near + slope (q - q_near).
struct Segment {
    float p_near = 0, q_near = 0, q_far = 0, slope = 0;
    float sigma_slope = 0;            ///< One standard deviation
};

/// Directions covered by one scan, needed to judge how complete a line is.
struct Row {
    float theta = 0;                  ///< At the middle of the road
    float a_min = 0, a_max = 0;
};

/**
 * Looks for bright stripes as wide as lane markings, row by row. The expected
 * width in pixels follows from the distance of each row.
 */
class MarkScanner {
public:
    /// `slack` is the possible error of the pitch angle [rad]: widths are then checked less strictly.
    void scan(const Image& image, const CameraAxes& axes, float height, float slack);

    const std::vector<Mark>&    marks() const    { return marks_; }
    const std::vector<Segment>& segments() const { return segments_; }
    const std::vector<Row>&     rows() const     { return rows_; }
    size_t                      chains() const   { return chains_.size(); }

private:
    struct Chain {
        double n, sq, sp, sqq, sqp, spp;      ///< Sums for a straight fit, relative to the start
        float  q0, p0;                        ///< First point
        float  p_last, q_last, width;
        int    row_last;
    };
    std::vector<Mark>    marks_;
    std::vector<Segment> segments_;
    std::vector<Row>     rows_;
    std::vector<Chain>   chains_;
    std::vector<Mark>    course_;
    std::vector<int>     open_;               ///< Chains that may still grow
    std::vector<int>     sum_, edge_;
};

} // namespace lanes
} // namespace miles

#endif
