#ifndef MILES_VIEW_CAMERA_HPP
#define MILES_VIEW_CAMERA_HPP

/**
 * @file camera.hpp
 * @brief The three angles, arranged so that the own car keeps its place and size
 *        in the free part of the picture, whatever its shape.
 */

#include "math.hpp"
#include "miles/live_view.hpp"

namespace miles::view {

class Camera {
public:
    /// `x_own`: middle of the own car in the scene.
    void update(const ViewOptions& options, int width, int height, float speed, float curvature, float x_own, float dt);
    void restart() { started_ = false; }

    M4 view_proj;
    V3 eye;
    float own_car = 1;           ///< Opacity of the own car: it gives way when the eye moves inside
    float above = 0;             ///< 1 = seen from above like a map
    float narrow = 0.3f;         ///< Tangent of half the opening angle along the short side of the picture
    V3 ray_x, ray_y, ray_z;      ///< Direction of a picture position (-1..1): x ray_x + y ray_y + ray_z

private:
    /// Place of the eye relative to the own car and the lens behind it.
    struct Shot {
        float back = 0, up = 0;  ///< [m]
        float pitch = 0;         ///< Downwards [rad]
        float half_w = 0, half_h = 0;   ///< Tangents of the half opening angles, for the free part
        float turn = 0;          ///< Share of the look into a bend
    };
    static Shot shotFor(ViewAngle angle, float aspect, float speed);

    Shot      from_, now_;
    ViewAngle angle_ = ViewAngle::CHASE;
    float     blend_ = 1;
    float     speed_ = 0, look_ = 0;
    float     cover_[4] = {};
    bool      started_ = false;
};

} // namespace miles::view

#endif // MILES_VIEW_CAMERA_HPP
