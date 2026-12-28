/// Pictures of the 3D view without a phone.
///   view_shot <out.png> [--scene name | --demo seconds | --trip file seconds] [--size 1080x2340]
///             [--angle chase|top|driver] [--day] [--paint n] [--detail 0..2] [--cover left,top,right,bottom]
///             [--seed n] [--frames n] [--step seconds] [--assets folder] [--samples n]
/// With --frames a series is written: out-000.png, out-001.png, ... `view_shot --list` names the scenes.
#include "miles/demo.hpp"
#include "miles/live_view.hpp"
#include "miles/trip.hpp"
#include "offscreen.hpp"
#include "scenes.hpp"
#include "streets.hpp"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#endif
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb/stb_image_write.h"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

using namespace miles;
using namespace miles::view;

namespace {

struct Args {
    std::string out, scene = "motorway", trip, assets;
    double      start = -1;                 ///< Of the demo or the trip [s]
    unsigned    seed = 1;
    int         width = 1080, height = 2340, samples = 0, frames = 1;
    double      step = 0.5;
    ViewOptions options;
};

int usage(const char* problem) {
    std::fprintf(stderr, "%s\nusage: view_shot <out.png> [--scene name | --demo seconds | --trip file seconds] [--size WxH] [--angle chase|top|driver]\n"
                         "                 [--day] [--paint n] [--detail n] [--cover l,t,r,b] [--seed n] [--frames n] [--step s] [--assets folder] [--samples n]\n", problem);
    return 2;
}

bool parse(int argc, char** argv, Args& a) {
    a.out = argv[1];
    const std::string here = __FILE__;
    a.assets = here.substr(0, here.find_last_of("/\\") + 1) + "../../../android/app/src/main/assets";
    for (int i = 2; i < argc; ++i) {
        const std::string k = argv[i];
        const int left = argc - i - 1;
        if (k == "--day") { a.options.night = false; continue; }
        if (left < 1) return false;
        const char* v = argv[++i];
        if (k == "--scene") a.scene = v;
        else if (k == "--demo") { a.start = std::atof(v); a.scene.clear(); }
        else if (k == "--trip") { if (left < 2) return false; a.trip = v; a.start = std::atof(argv[++i]); a.scene.clear(); }
        else if (k == "--size") { if (std::sscanf(v, "%dx%d", &a.width, &a.height) != 2) return false; }
        else if (k == "--angle") a.options.angle = !std::strcmp(v, "top") ? ViewAngle::TOP : !std::strcmp(v, "driver") ? ViewAngle::DRIVER : ViewAngle::CHASE;
        else if (k == "--paint") a.options.paint = std::atoi(v);
        else if (k == "--detail") a.options.detail = std::atoi(v);
        else if (k == "--cover") { if (std::sscanf(v, "%f,%f,%f,%f", &a.options.cover_left, &a.options.cover_top, &a.options.cover_right, &a.options.cover_bottom) != 4) return false; }
        else if (k == "--seed") a.seed = static_cast<unsigned>(std::atoi(v));
        else if (k == "--frames") a.frames = std::atoi(v);
        else if (k == "--step") a.step = std::atof(v);
        else if (k == "--assets") a.assets = v;
        else if (k == "--samples") a.samples = std::atoi(v);
        else return false;
    }
    return a.width > 0 && a.height > 0 && a.frames > 0;
}

} // namespace

int main(int argc, char** argv) {
    if (argc > 1 && !std::strcmp(argv[1], "--list")) {
        for (const std::vector<std::string>* names : {&sceneNames(), &streetNames()}) for (const std::string& n : *names) std::printf("%s\n", n.c_str());
        return 0;
    }
    Args a;
    if (argc < 2 || !parse(argc, argv, a)) return usage("Wrong arguments");

    DemoDrive  demo(a.seed);
    TripReader trip;
    if (!a.trip.empty() && !trip.open(a.trip)) return usage("The trip cannot be read");
    const SceneMaker scene = sceneNamed(a.scene);
    const StreetMaker street = streetNamed(a.scene);
    const auto stateAt = [&](double t, LiveState& s) {
        if (!a.scene.empty()) { s = isStreet(a.scene) ? street.at(t) : scene.at(t); return true; }
        return a.trip.empty() ? demo.stateAt(t, s) : trip.stateAt(t, s);
    };

    Offscreen gl;
    if (!gl.ok()) return usage("No OpenGL ES 3.0");
    gl.resize(a.width, a.height, a.samples);
    LiveView view(folderAssets(a.assets));
    if (!view.init()) return usage("The view does not start; is view/models.bin in the assets folder?");

    // Two seconds before the first picture: fading and smoothing have come to rest.
    constexpr double dt = 1.0 / 30.0;
    const double first = a.scene.empty() ? std::max(a.start, 0.0) : 10.0;
    LiveState state;
    const int lead_in = std::min(60, static_cast<int>(first / dt));
    if (a.scene.empty() && a.trip.empty()) for (double t = 0; t < first - lead_in * dt; t += dt) demo.stateAt(t, state);   // it cannot jump ahead
    for (int i = lead_in; i > 0; --i) {
        const bool known = stateAt(first - i * dt, state);
        view.draw(known ? &state : nullptr, a.options, 64, 64, static_cast<float>(dt));
    }
    for (int f = 0; f < a.frames; ++f) {
        const int between = f ? std::max(1, static_cast<int>(a.step / dt + 0.5)) : 1;
        const double t0 = first + (f ? (f - 1) * a.step : -dt);
        const auto begin = std::chrono::steady_clock::now();
        for (int i = 1; i <= between; ++i) {
            const bool known = stateAt(t0 + i * (f ? a.step / between : dt), state);
            const bool last = i == between;
            view.draw(known ? &state : nullptr, a.options, last ? a.width : 64, last ? a.height : 64, static_cast<float>(f ? a.step / between : dt));
        }
        glFinish();
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count();
        const Shot shot = gl.read();
        std::string name = a.out;
        if (a.frames > 1) {
            char number[16];
            std::snprintf(number, sizeof number, "-%03d", f);
            const size_t dot = name.rfind('.');
            name.insert(dot == std::string::npos ? name.size() : dot, number);
        }
        if (!stbi_write_png(name.c_str(), a.width, a.height, 3, shot.rgb.data(), a.width * 3)) return usage("The picture cannot be written");
        if (a.frames == 1) std::printf("%s  %d x %d  %.0f ms with the software renderer\n", name.c_str(), a.width, a.height, ms);
    }
    if (const GLenum e = glGetError()) { std::fprintf(stderr, "GL error %x\n", e); return 1; }
    return 0;
}
