/**
 * Runs the ground network over the pictures of a recorded drive and stores what it says, for tests/offroad/test_terrain_drives.cpp.
 * Called by prepare_terrain.py.
 *
 *     ... | terrain_looks ground_small.tflite WIDTH HEIGHT HORIZON looks.bin [threads]
 *
 * stdin: per picture its time as a double and its pixels as packed RGB, upright. HORIZON: its height in the picture [px].
 * looks.bin: "TERLOOK1", then per picture a double (time), 4 floats (area), columns and rows as int32, smallest depth and step as
 * float, and the depth as uint16 row by row. The kind of ground is not stored.
 */
#include "miles/terrain.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>

using namespace miles;

namespace {
template <class T> void put(std::ofstream& f, const T& v) { f.write(reinterpret_cast<const char*>(&v), sizeof(T)); }
} // namespace

int main(int argc, char** argv) {
    if (argc < 6) return std::fprintf(stderr, "terrain_looks network.tflite WIDTH HEIGHT HORIZON looks.bin [threads] < pictures\n"), 2;
    Image image;
    image.cam.width = std::atoi(argv[2]);
    image.cam.height = std::atoi(argv[3]);
    const float horizon = static_cast<float>(std::atof(argv[4]));
    GroundReader reader;
    if (image.cam.width < 2 || image.cam.height < 2 || !reader.load(argv[1], argc > 6 ? std::atoi(argv[6]) : 1)) return 1;
    image.rgb.resize(static_cast<size_t>(image.cam.width) * static_cast<size_t>(image.cam.height) * 3);
    std::ofstream file(argv[5], std::ios::binary);
    file.write("TERLOOK1", 8);
    const Box area = reader.area(image.cam, horizon);
    std::vector<uint16_t> packed;
    GroundLook look;
    int count = 0;
    while (std::fread(&image.t, sizeof(double), 1, stdin) == 1 && std::fread(image.rgb.data(), 1, image.rgb.size(), stdin) == image.rgb.size()) {
        if (!reader.run(image, area, look) || look.depth.empty()) return std::fprintf(stderr, "the network failed\n"), 1;
        const auto [low, high] = std::minmax_element(look.depth.begin(), look.depth.end());
        const float step = std::max((*high - *low) / 65535, 1e-9f);
        packed.resize(look.depth.size());
        for (size_t i = 0; i < packed.size(); ++i) packed[i] = static_cast<uint16_t>(std::lround((look.depth[i] - *low) / step));
        put(file, look.t);
        put(file, look.area);
        put(file, static_cast<int32_t>(look.depth_columns));
        put(file, static_cast<int32_t>(look.depth_rows));
        put(file, *low);
        put(file, step);
        file.write(reinterpret_cast<const char*>(packed.data()), static_cast<std::streamsize>(packed.size() * sizeof(uint16_t)));
        ++count;
    }
    std::printf("%d pictures, %.0f ms per pass, part %.0f %.0f %.0f %.0f\n", count, reader.milliseconds(), area.x0, area.y0, area.x1, area.y1);
    return file ? 0 : 1;
}
