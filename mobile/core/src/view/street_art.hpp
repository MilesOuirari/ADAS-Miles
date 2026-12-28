#ifndef MILES_VIEW_STREET_ART_HPP
#define MILES_VIEW_STREET_ART_HPP

/**
 * @file street_art.hpp
 * @brief Draws the things beside the road and keeps the texture of the ground.
 *
 * Large volumes come first, from far to near and without depth: road users are painted over them, so
 * a building or a tree never covers one. Masts, signs and traffic lights follow with the road users.
 */

#include "camera.hpp"
#include "gl.hpp"
#include "props.hpp"
#include "street.hpp"

#include <vector>

namespace miles::view {

/// Light around a lamp, to be drawn with the other glows.
struct LampGlow { V3 at; float radius = 0; V3 color; };

/// A tree as it is drawn: trees must not cover the picture or lean over our lane.
struct Crown { float width = 0, height = 0, shown = 1; };
Crown crownOf(const ShownThing& tree, const Camera& camera);

class StreetArt {
public:
    bool build(const std::string& head, const std::string& color);     ///< Shaders; false after an error
    void create();
    void forget();

    /// Chooses and sorts what is drawn.
    void prepare(Street& street, const Scene& scene, const Camera& camera, bool night_lamps, int detail, float dt);
    void uploadGround(const GroundField& field);
    void bindGround() const;                  ///< Texture unit 0
    void drawVolumes();
    void drawPosts();

    const std::vector<LampGlow>& glows() const { return glows_; }

private:
    struct Instance { float place[4], size[4], look[4], lamp[4]; };
    struct Batch { PropId id; GLsizei first = 0, count = 0; };
    struct Shape { VertexArray array; Buffer vertices, indices; GLsizei count = 0; };

    void add(std::vector<Batch>& to, PropId id, const Instance& i);
    void draw(const Program& program, const std::vector<Batch>& batches);

    Program volume_, post_;
    Shape   shapes_[kPropCount];
    Buffer  instances_;
    Texture field_[2];                        ///< One is written while the other may still be read
    int     current_ = 0;
    int     rows_[2] = {}, columns_[2] = {};
    uint32_t revision_ = 0;
    bool    uploaded_ = false;

    std::vector<Instance> data_;
    std::vector<Batch>    volumes_, posts_;
    std::vector<LampGlow> glows_;
};

} // namespace miles::view

#endif // MILES_VIEW_STREET_ART_HPP
