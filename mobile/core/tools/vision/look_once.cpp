/**
 * Runs the networks on single pictures and prints everything they say, to compare it with the training scripts.
 *
 *     look_once users.tflite scene.tflite facing.tflite picture.ppm ...       ("-" instead of a network leaves it out)
 *
 * user  <kind> <score> <x0> <y0> <x1> <y1> <heading> <sigma> <length> <width> <height>
 * light <colour> <score> <x0> <y0> <x1> <y1> <colour score> <arrow>
 * The field of surfaces goes to picture.ppm.pgm: surfaces in the upper half, probabilities in the lower one; the
 * distances as float numbers to picture.ppm.range.
 */
#include "miles/detector.hpp"
#include <cstdio>
#include <fstream>
#include <string>

using namespace miles;

namespace {

bool read(const std::string& path, Image& out) {
    std::ifstream f(path, std::ios::binary);
    std::string kind;
    int w = 0, h = 0, most = 0;
    if (!(f >> kind >> w >> h >> most) || kind != "P6" || most != 255 || w < 1 || h < 1 || w > 8192 || h > 8192) return false;
    f.get();
    out.cam.width = w;
    out.cam.height = h;
    out.rgb.resize(static_cast<size_t>(w) * static_cast<size_t>(h) * 3);
    return static_cast<bool>(f.read(reinterpret_cast<char*>(out.rgb.data()), static_cast<std::streamsize>(out.rgb.size())));
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 5) return std::fprintf(stderr, "look_once users.tflite|- scene.tflite|- facing.tflite|- picture.ppm ...\n"), 2;
    const std::string users = argv[1], scene = argv[2], facing = argv[3];
    Detector detector;
    SceneReader reader;
    if ((users != "-" && !detector.load(users, 1)) || (scene != "-" && !reader.load(scene, 1)) ||
        (facing != "-" && !detector.loadFacing(facing, 1, 100))) return 1;
    for (int i = 4; i < argc; ++i) {
        Image image;
        if (!read(argv[i], image)) return std::fprintf(stderr, "cannot read %s\n", argv[i]), 1;
        std::printf("picture %s\n", argv[i]);
        if (detector.loaded()) {
            for (const Detection& d : detector.run(image))
                std::printf("user %d %.5f %.3f %.3f %.3f %.3f %.4f %.4f %.3f %.3f %.3f\n", static_cast<int>(d.cls), d.score, d.box.x0, d.box.y0,
                            d.box.x1, d.box.y1, d.heading, d.heading_sigma, d.length, d.width, d.height);
            for (const SeenLight& l : detector.lights())
                std::printf("light %d %.5f %.3f %.3f %.3f %.3f %.4f %d\n", static_cast<int>(l.colour), l.score, l.box.x0, l.box.y0, l.box.x1,
                            l.box.y1, l.colour_score, l.arrow);
        }
        SceneLook look;
        if (reader.loaded() && reader.run(image, look)) {
            std::ofstream f(std::string(argv[i]) + ".pgm", std::ios::binary);
            f << "P5 " << look.columns << ' ' << 2 * look.rows << " 255\n";
            f.write(reinterpret_cast<const char*>(look.surface.data()), static_cast<std::streamsize>(look.surface.size()));
            f.write(reinterpret_cast<const char*>(look.score.data()), static_cast<std::streamsize>(look.score.size()));
            std::ofstream far(std::string(argv[i]) + ".range", std::ios::binary);
            far.write(reinterpret_cast<const char*>(look.range.data()), static_cast<std::streamsize>(look.range.size() * sizeof(float)));
        }
    }
    return 0;
}
