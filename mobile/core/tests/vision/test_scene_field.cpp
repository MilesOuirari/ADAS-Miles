#include "check.hpp"
#include "../../src/vision/scene_field.hpp"

using namespace miles;

int main() {
    // Two cells beside each other; the network says something else for each of the eight quarters.
    std::vector<float> raw(2 * scene::kNumbers, 0.0f);
    const Surface says[8] = {Surface::ROAD, Surface::MARKING, Surface::TREE, Surface::SKY,        // left cell: upper left, upper right, lower left, lower right
                             Surface::LAMP, Surface::SIGN, Surface::POLE, Surface::BUILDING};
    for (size_t q = 0; q < 8; ++q) raw[q * scene::kSurfaces + static_cast<size_t>(says[q])] = 3.0f;
    SceneLook look;
    look.area = {-0.5f, -0.5f, 31.5f, 15.5f};
    scene::read(raw.data(), 1, 2, look);
    CHECK(look.columns == 4 && look.rows == 2 && look.surface.size() == 8 && look.score.size() == 8);
    const Surface expected[8] = {Surface::ROAD, Surface::MARKING, Surface::LAMP, Surface::SIGN,
                                 Surface::TREE, Surface::SKY, Surface::POLE, Surface::BUILDING};
    for (size_t i = 0; i < 8; ++i) {
        CHECK(look.surface[i] == static_cast<uint8_t>(expected[i]));
        NEAR(look.score[i], 255 * std::exp(3.0) / (std::exp(3.0) + 15), 1);
    }

    // Large numbers do not overflow, damaged ones are not taken for a surface.
    raw[0] = 500;
    raw[scene::kSurfaces] = NAN;
    scene::read(raw.data(), 1, 2, look);
    CHECK(look.surface[0] == static_cast<uint8_t>(Surface::ROAD) && look.score[0] == 255);
    CHECK(look.surface[1] == static_cast<uint8_t>(Surface::OTHER) && look.score[1] == 0);

    // Distances: 20 m for a focal length of 562 pixels in the input. The picture is twice as large as the input.
    std::vector<float> far(8, std::log(20.0f));
    far[1] = NAN;                                             // left cell, upper right
    look.surface[4] = static_cast<uint8_t>(Surface::SKY);     // left cell, lower left
    scene::readRange(far.data(), 2.0f, look);
    CHECK(look.range.size() == 8);
    NEAR(look.range[0] * 2 * 562, 20, 1e-3);
    CHECK(look.range[1] == 0 && look.range[4] == 0 && look.range[7] > 0);

    // Padding right of and below the picture is not known.
    scene::blank(look, {-0.5f, -0.5f, 23.5f, 7.5f});
    CHECK(look.score[0] == 255 && look.score[2] > 0);
    CHECK(look.score[3] == 0 && look.surface[3] == static_cast<uint8_t>(Surface::OTHER));
    for (size_t i = 4; i < 8; ++i) CHECK(look.score[i] == 0 && look.range[i] == 0);
    SceneLook nothing;
    scene::blank(nothing, {0, 0, 1, 1});
    CHECK(nothing.surface.empty());
    return REPORT();
}
