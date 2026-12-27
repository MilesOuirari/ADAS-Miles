#ifndef ADAS_RENDER_WORLD_RENDERER_HPP
#define ADAS_RENDER_WORLD_RENDERER_HPP

#include "render/RenderFrame.hpp"
#include <glm/glm.hpp>
#include <memory>

namespace adas::render {

/**
 * @brief Draws the 3D scene: sky, terrain, road, scenery, traffic, planned path.
 *
 * Scene space is right-handed with Y up: X = plane x, Z = -plane y. It is
 * re-centred on the ego vehicle every frame so coordinates stay small.
 */
class WorldRenderer {
public:
    WorldRenderer();
    ~WorldRenderer();

    bool init();                              ///< Needs a current GL 3.3 context
    void render(const RenderFrame& frame);    ///< Clears and fills the bound framebuffer

    /// Pixel position (origin top-left) of a point `height` metres above (s, d),
    /// using the camera of the last render(). z < 0 means behind the camera.
    glm::vec3 project(const RenderFrame& frame, float32 s, float32 d, float32 height) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace adas::render

#endif // ADAS_RENDER_WORLD_RENDERER_HPP
