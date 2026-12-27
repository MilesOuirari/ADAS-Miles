/**
 * @file main_swc.cpp
 * @brief Entry point: command line → Application.
 */

#include "app/Application.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <string>

namespace {

constexpr const char* kUsage =
    "Usage: adas_miles [options]\n"
    "  --scenario N        start with scenario N (1-8) and stay on it\n"
    "  --seed N            random seed; the same seed gives the same traffic\n"
    "  --camera MODE       chase | top | driver\n"
    "  --size WxH          window size, default 1280x720, at least 640x480\n"
    "  --screenshot FILE   write one PNG and exit\n"
    "  --at SECONDS        simulated time of the screenshot, default 10\n"
    "  --help              show this text\n"
    "\n"
    "Keys: N/P or arrows  next/previous scenario    1-8    pick a scenario\n"
    "      Space          auto-cycle on/off         R      restart scenario\n"
    "      C              change camera             Esc    quit\n";

bool parseNumber(const char* text, double min, double max, double& out) {
    char* end = nullptr;
    out = std::strtod(text, &end);
    return end != text && *end == '\0' && out >= min && out <= max;
}

/// @return nullopt after printing what is wrong.
std::optional<adas::AppOptions> parse(int argc, char** argv) {
    adas::AppOptions o;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        const char* value = i + 1 < argc ? argv[i + 1] : nullptr;
        double n = 0.0;
        bool ok = value != nullptr;

        if (arg == "--scenario") {
            ok = ok && parseNumber(value, 1, 8, n) && n == static_cast<int>(n);
            o.scenario = static_cast<int>(n) - 1;
            o.hold = true;
        } else if (arg == "--seed") {
            ok = ok && parseNumber(value, 0, 4294967295.0, n) && n == std::floor(n);
            o.seed = static_cast<adas::uint32>(n);
        } else if (arg == "--at") {
            ok = ok && parseNumber(value, 0, 3600, n);
            o.screenshot_at = static_cast<float>(n);
        } else if (arg == "--screenshot") {
            ok = ok && *value != '\0';
            if (ok) o.screenshot = value;
        } else if (arg == "--size") {
            char rest = 0;
            ok = ok && std::sscanf(value, "%5dx%5d%c", &o.width, &o.height, &rest) == 2 &&
                 o.width >= adas::kMinWindowWidth && o.height >= adas::kMinWindowHeight &&
                 o.width <= 16384 && o.height <= 16384;
        } else if (arg == "--camera") {
            if (ok && !std::strcmp(value, "chase"))       o.camera = adas::render::CameraMode::CHASE;
            else if (ok && !std::strcmp(value, "top"))    o.camera = adas::render::CameraMode::BIRDS_EYE;
            else if (ok && !std::strcmp(value, "driver")) o.camera = adas::render::CameraMode::DRIVER;
            else ok = false;
        } else {
            std::fprintf(stderr, "Unknown option: %s\n\n%s", arg.c_str(), kUsage);
            return std::nullopt;
        }

        if (!ok) {
            std::fprintf(stderr, "Invalid or missing value for %s\n\n%s", arg.c_str(), kUsage);
            return std::nullopt;
        }
        ++i;
    }
    return o;
}

} // namespace

int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        if (!std::strcmp(argv[i], "--help") || !std::strcmp(argv[i], "-h")) {
            std::fputs(kUsage, stdout);
            return EXIT_SUCCESS;
        }
    }

    const auto options = parse(argc, argv);
    if (!options) return EXIT_FAILURE;

    adas::Application app(*options);
    if (!app.init()) return EXIT_FAILURE;
    return app.run() ? EXIT_SUCCESS : EXIT_FAILURE;
}
