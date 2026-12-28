#ifndef MILES_LIVE_VIEW_HPP
#define MILES_LIVE_VIEW_HPP

#include "miles/types.hpp"
#include <functional>
#include <memory>

namespace miles {

enum class ViewAngle : uint8_t { CHASE, TOP, DRIVER, COUNT };

struct ViewOptions {
    ViewAngle angle  = ViewAngle::CHASE;
    bool      night  = true;          ///< Dark or light look
    int       paint  = 0;             ///< Colour of the own car, 0..paintCount()-1
    int       detail = 1;             ///< 0 = weak phones: flat shadows, no reflections, no smooth edges, no light of street lamps. 1 = normal, 2 = high
    /// Part of the picture covered by other elements, as a share of its size.
    /// Car and road stay in the free part.
    float     cover_left = 0, cover_top = 0, cover_right = 0, cover_bottom = 0;
};

/**
 * Draws the 3D view with OpenGL ES 3.0. Shows only what was measured: own car,
 * lane lines, road users and the path. Nothing is invented; where the camera
 * sees nothing the ground stays empty. No text: that is drawn by the app.
 *
 * All calls belong to the thread that owns the GL context.
 */
class LiveView {
public:
    /// Returns the content of a file below assets/, or false.
    using AssetLoader = std::function<bool(const std::string& name, std::vector<uint8_t>& data)>;

    explicit LiveView(AssetLoader assets);
    ~LiveView();                      ///< With the context current, or after contextLost()

    bool init();                      ///< Again after contextLost()
    void contextLost();               ///< GL objects are already gone: forget them
    /// `state` may be null (nothing to show yet): draws the car on empty ground.
    void draw(const LiveState* state, const ViewOptions& options, int width, int height, float dt);

    static int paintCount();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace miles

#endif
