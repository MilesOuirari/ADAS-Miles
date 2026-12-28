/// The engine with its real parts but without any model file: what a phone shows when the models are missing.

#include "check.hpp"
#include "miles/engine.hpp"
#include "miles/trip.hpp"
#include <algorithm>
#include <filesystem>
#include <random>
#include <unistd.h>

using namespace miles;

int main() {
    const int w = 640, h = 480;
    std::vector<uint8_t> buffer(static_cast<size_t>(w * h * 3 / 2), 128);
    std::mt19937 random(5);
    const std::string path = (std::filesystem::temp_directory_path() / ("miles_parts_" + std::to_string(::getpid()))).string();

    Engine engine;
    EngineConfig config;
    config.detector_model = "no_such_file.tflite";
    config.sign_model = "no_such_file_either.tflite";
    CHECK(!engine.start(config));
    CHECK(engine.startTrip(path, "{}"));
    LiveState s;
    const float speed = 20;
    const double start = 500, seconds = 12, north = 111195;       // metres per degree of latitude
    for (int i = 0; i < static_cast<int>(seconds * 100); ++i) {
        const double t = start + i / 100.0;
        engine.imu(t, {0, 0, -9.81f}, {0, 0, 0});
        if (i % 100 == 0) {
            GpsFix g;
            g.t = t; g.lat = 48 + speed * (t - start) / north; g.lon = 11; g.altitude = 500;
            g.speed = speed; g.heading = 0; g.accuracy = 4; g.speed_accuracy = 0.3f;
            g.has_speed = g.has_heading = g.has_altitude = true;
            engine.gps(g);
        }
        if (i % 20 == 0) engine.pressure(t, 955);
        if (i % 20 == 0) {
            for (int k = 0; k < w * h; k += 7) buffer[static_cast<size_t>(k)] = static_cast<uint8_t>(100 + random() % 50);
            Picture p;
            p.t = t;
            p.cam = {w, h, 500, 500, w / 2 - 0.5f, h / 2 - 0.5f};
            p.width = w; p.height = h;
            p.y = buffer.data(); p.u = p.y + w * h; p.v = p.u + w * h / 4;
            p.y_stride = w; p.uv_stride = w / 2;
            engine.picture(p);
        }
        if (i % 5 == 0) CHECK(engine.stateAt(t, s));
    }
    // Speed still works; for everything that needs the detector we are blind, and say so.
    CHECK(std::isfinite(s.ego.speed_sigma));
    NEAR(s.ego.speed, speed, 1);
    CHECK(s.ego.gps_ok);
    NEAR(s.ego.lat, 48 + speed * (seconds - 0.05) / north, 10 / north);
    CHECK(s.tracks.empty() && s.lead_id == 0 && std::isinf(s.headway) && s.limit.kmh == 0);
    CHECK(s.view.sight == Sight::BLIND && s.alert.kind == AlertKind::LIMITED_VIEW);
    CHECK(s.perf.vision_fps > 4 && s.perf.vision_fps < 6 && s.perf.latency_ms > 0);
    CHECK(engine.stopTrip());
    TripReader r;
    CHECK(r.open(path));
    NEAR(r.duration(), seconds, 0.15);
    CHECK(r.moments().size() == 1);
    CHECK(r.stateAt(8, s));
    NEAR(s.ego.speed, speed, 1);
    std::filesystem::remove(path);
    return REPORT();
}
