#ifndef ADAS_RENDER_HUD_RENDERER_HPP
#define ADAS_RENDER_HUD_RENDERER_HPP

#include "render/RenderFrame.hpp"
#include <glm/glm.hpp>
#include <functional>
#include <memory>

namespace adas::render {

/// (s, d, height) → pixel position, origin top-left; z < 0 = behind the camera.
using ProjectFn = std::function<glm::vec3(float32 s, float32 d, float32 height)>;

/// @brief Draws the 2D instrument layer on top of the 3D scene.
class HudRenderer {
public:
    HudRenderer();
    ~HudRenderer();

    bool init();                                                     ///< Needs a current GL 3.3 context
    void render(const RenderFrame& frame, const ProjectFn& project);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace adas::render

#endif // ADAS_RENDER_HUD_RENDERER_HPP
