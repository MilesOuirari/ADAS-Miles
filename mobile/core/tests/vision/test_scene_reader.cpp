/// The street networks of the app, in both sizes: do they open, how wide are their pictures, how fine is their answer?

#include "check.hpp"
#include "miles/surroundings.hpp"
#include <algorithm>
#include <string>

using namespace miles;

int main() {
    std::string bundled = __FILE__;
    bundled = bundled.substr(0, bundled.rfind("tests/vision")) + "../models/bundled/";
    Image image;
    image.cam = {640, 384, 500, 500, 319.5f, 191.5f};
    image.gray.assign(640 * 384, 90);
    image.rgb.assign(image.gray.size() * 3, 90);
    SceneReader reader;
    SceneLook look;
    CHECK(reader.width() == 0 && !reader.run(image, look));
    const struct { const char* file; int width; } nets[] = {{"scene.tflite", 640}, {"scene_large.tflite", 960}};
    for (const auto& n : nets) {
        CHECK(reader.load(bundled + n.file, 1));
        CHECK(reader.width() == n.width);
        CHECK(reader.run(image, look) && look.columns == n.width / 4 && look.rows == n.width * 3 / 20);
        CHECK(look.score.size() == look.surface.size() && *std::max_element(look.score.begin(), look.score.end()) > 0);
    }
    CHECK(!reader.load(bundled + "missing.tflite", 1) && reader.width() == 0);
    return REPORT();
}
