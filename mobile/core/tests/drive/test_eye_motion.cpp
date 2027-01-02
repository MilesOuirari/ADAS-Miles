/// Own movement from the camera alone: how single looks become a steady speed, and the switch in the engine.
/// MILES_ROAD=<road.tflite> also runs the real network.

#include "check.hpp"
#include "drive/eye_motion.hpp"
#include "miles/engine.hpp"
#include <cstdlib>
#include <functional>
#include <random>
#include <vector>

using namespace miles;

namespace {

RoadMotion look(double speed, double yaw_rate = 0) {
    RoadMotion m;
    m.speed = static_cast<float>(speed); m.speed_sigma = 0.3f; m.yaw_rate = static_cast<float>(yaw_rate);
    m.pitch = 0.01f; m.yaw = -0.02f;
    return m;
}

/// Looks five times per second at a car with this speed; each tells the speed 0.1 s before it. Returns the largest error after `from`.
double worst(const std::function<double(double)>& speed, double seconds, double from, double noise) {
    SeenMotion m;
    std::mt19937 random(3);
    std::normal_distribution<double> off(0, noise > 0 ? noise : 1);
    double largest = 0;
    for (int i = 0; i < static_cast<int>(seconds * 20); ++i) {
        const double t = 100 + i * 0.05;
        if (i % 4 == 0) m.add(t, look(speed(t - 100.1) + (noise > 0 ? off(random) : 0)), CameraPose());
        if (t - 100 < from) continue;
        const EgoMotion e = m.at(t);
        CHECK(std::isfinite(e.speed_sigma));
        largest = std::max(largest, std::fabs(e.speed - speed(t - 100)));
    }
    return largest;
}

void smoothing() {
    CHECK(worst([](double) { return 20.0; }, 10, 1, 0) < 0.05);
    const double noisy = worst([](double) { return 20.0; }, 60, 2, 0.3);
    CHECK(noisy < 1.5);
    // Hard braking from 20 m/s: the speed follows within a few tenths of a second.
    CHECK(worst([](double t) { return t < 5 ? 20.0 : std::max(0.0, 20 - 7 * (t - 5)); }, 10, 1, 0) < 2.2);
    CHECK(worst([](double t) { return 2 * std::max(0.0, t - 2); }, 12, 1, 0) < 1.0);
}

void standing() {
    SeenMotion m;
    for (int i = 0; i < 20; ++i) m.add(i * 0.2, look(i % 2 ? 0.3 : 0.0, 0.01), CameraPose());
    const EgoMotion e = m.at(3.9);
    CHECK(e.speed == 0 && e.yaw_rate == 0 && e.accel == 0 && e.speed_sigma < 0.6f);
}

void unknown() {
    SeenMotion m;
    CHECK(std::isinf(m.at(1).speed_sigma));
    for (int i = 0; i < 10; ++i) m.add(i * 0.2, look(15, 0.1), CameraPose());
    EgoMotion e = m.at(2.0);
    NEAR(e.speed, 15, 0.1);
    NEAR(e.yaw_rate, 0.1, 0.01);
    NEAR(e.lateral, 1.5, 0.1);
    CHECK(!e.slope_valid && !e.gps_ok && e.speed_sigma > 0.5f);                      // 4 % of the speed stay uncertain
    CHECK(std::isinf(m.at(3.5).speed_sigma));                                         // nothing seen for too long
    m.add(2.0, look(40), CameraPose());                                               // one that cannot be right
    NEAR(m.at(2.1).speed, 15, 0.5);
    for (int i = 0; i < 4; ++i) m.add(2.2 + i * 0.2, look(40), CameraPose());         // it stays: so it is right
    NEAR(m.at(2.9).speed, 40, 1);
    RoadMotion broken = look(NAN);
    m.add(3.0, broken, CameraPose());
    CHECK(std::isfinite(m.at(3.0).speed));
    for (int i = 0; i < 5; ++i) m.add(-100 + i * 0.2, look(5), CameraPose());         // a clock that was set back
    NEAR(m.at(-99.1).speed, 5, 0.1);
    m.reset();
    CHECK(std::isinf(m.at(-99).speed_sigma));
}

void direction() {
    SeenMotion m;
    Heading h;
    CameraPose pose;
    pose.pitch = 0.05f; pose.yaw = 0.03f;
    for (int i = 0; i < 20; ++i) m.add(i * 0.2, look(15, 0.1), pose);                 // in a bend: says nothing
    CHECK(!m.heading(h));
    for (int i = 20; i < 40; ++i) m.add(i * 0.2, look(3), pose);                      // too slow
    CHECK(!m.heading(h));
    for (int i = 40; i < 60; ++i) m.add(i * 0.2, look(15), pose);
    CHECK(m.heading(h));
    NEAR(h.pitch, 0.06, 1e-4);
    NEAR(h.yaw, 0.01, 1e-4);
}

/// Sensors say 20 m/s, the picture is gray.
void drive(Engine& engine, double begin, double seconds) {
    const int w = 640, h = 480;
    static const std::vector<uint8_t> buffer(static_cast<size_t>(w * h * 3 / 2), 128);
    for (int i = 0; i < static_cast<int>(seconds * 100); ++i) {
        const double t = begin + i / 100.0;
        engine.imu(t, {0, 0, -9.81f}, {0, 0, 0});
        if (i % 100 == 0) {
            GpsFix g;
            g.t = t; g.lat = 48; g.lon = 11; g.speed = 20; g.accuracy = 4; g.speed_accuracy = 0.3f;
            g.has_speed = g.has_heading = true;
            engine.gps(g);
        }
        if (i % 10) continue;
        Picture p;
        p.t = t;
        p.cam = {w, h, 500, 500, w / 2 - 0.5f, h / 2 - 0.5f};
        p.width = w; p.height = h;
        p.y = buffer.data(); p.u = p.y + w * h; p.v = p.u + w * h / 4;
        p.y_stride = w; p.uv_stride = w / 2;
        engine.picture(p);
    }
}

void switching() {
    Engine engine;
    EngineConfig config;
    config.step_by_step = true;
    engine.start(config);
    LiveState s;
    CHECK(engine.setCameraOnly(""));                                                 // nothing to end
    CHECK(!engine.setCameraOnly("no_such_file.tflite"));
    drive(engine, 500, 5);
    CHECK(engine.stateAt(505, s));
    NEAR(s.ego.speed, 20, 1);                                                        // the sensors stayed
    const char* road = std::getenv("MILES_ROAD");
    if (!road) { std::printf("without MILES_ROAD: the real network was not tried\n"); return; }
    CameraPose measured;
    measured.pitch = 0.05f; measured.height = 1.4f; measured.valid = true;
    engine.restorePose(measured);
    CHECK(engine.setCameraOnly(road));
    CHECK(engine.stateAt(505, s));
    CHECK(std::isinf(s.ego.speed_sigma));                                            // never the speed of the sensors
    drive(engine, 505, 5);
    CHECK(engine.stateAt(510, s));
    CHECK(s.ego.speed < 5 && s.ego.gps_ok);                                          // a gray picture does not move; the place is still known
    NEAR(s.ego.lat, 48, 1e-3);
    CHECK(engine.setCameraOnly(""));
    drive(engine, 510, 2);
    CHECK(engine.stateAt(512, s));
    NEAR(s.ego.speed, 20, 1);
    CHECK(engine.setCameraOnly(road));                                               // and closing while it works
}

} // namespace

int main() {
    smoothing();
    standing();
    unknown();
    direction();
    switching();
    return REPORT();
}
