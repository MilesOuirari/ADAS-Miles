#ifndef MILES_TESTS_TRIP_SAMPLES_HPP
#define MILES_TESTS_TRIP_SAMPLES_HPP

/// Invented drives for the tests of the trip file, with the noise of real measurements.

#include "miles/trip.hpp"
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <string>
#include <unistd.h>

namespace samples {

using namespace miles;

constexpr double kStart = 48213.377;     ///< Clock of the phone at the start of the trip [s]
constexpr double kLat = 48.137154, kLon = 11.576124;

/// Folder that disappears with the test.
struct Folder {
    std::filesystem::path path;
    Folder() {
        std::error_code e;
        const std::filesystem::path memory = "/dev/shm";     // quick for many small files
        path = (std::filesystem::is_directory(memory, e) ? memory : std::filesystem::temp_directory_path()) /
               ("miles_trip_" + std::to_string(::getpid()));
        std::filesystem::create_directories(path);
    }
    ~Folder() { std::error_code e; std::filesystem::remove_all(path, e); }
    std::string file(const std::string& name) const { return (path / name).string(); }
};

inline std::string readAll(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}
inline void writeAll(const std::string& path, const std::string& data) {
    std::ofstream(path, std::ios::binary | std::ios::trunc).write(data.data(), static_cast<std::streamsize>(data.size()));
}

/// `noise` = 1: as noisy as a camera; 0: smooth values that can be compared.
class Drive {
public:
    explicit Drive(int cars = 8, float noise = 1, uint32_t seed = 7) : cars_(cars), noise_(noise), random_(seed) {}

    /// State `t` seconds after the start of the trip.
    LiveState at(double t) {
        LiveState s;
        const float f = static_cast<float>(t);
        s.t = kStart + t;
        s.ego.t = s.t;
        s.ego.speed = 25 + 5 * std::sin(f / 9) + n(0.01f);
        s.ego.speed_sigma = 0.2f;
        s.ego.accel = 5.0f / 9 * std::cos(f / 9) + n(0.15f);
        s.ego.lateral = n(0.2f);
        s.ego.yaw_rate = 0.02f * std::sin(f / 5) + n(0.003f);
        s.ego.pitch_offset = n(0.001f);
        s.ego.slope = 0.02f * std::sin(f / 30);
        s.ego.slope_valid = true;
        s.ego.gps_ok = true;
        s.ego.lat = kLat + t * 2e-4;
        s.ego.lon = kLon + t * 1e-4;
        s.ego.altitude = 520 + f * 0.1f;
        s.ego.heading = 0.6f;
        s.ego.gps_accuracy = 4;
        s.pose.pitch = 0.03f; s.pose.yaw = -0.01f; s.pose.roll = 0.005f;
        s.pose.height = 1.3f; s.pose.progress = 1; s.pose.valid = true;
        s.lanes.left = line(-1.8f, 1);
        s.lanes.right = line(1.75f, 1);
        s.lanes.left2 = line(-5.3f, 0.6f);
        s.lanes.width = 3.55f; s.lanes.curvature = 1e-4f; s.lanes.valid = true;
        for (int i = 0; i < cars_; ++i) {
            Track o;
            o.id = 11 + static_cast<uint32_t>(i);
            o.cls = i % 4 == 3 ? ObjClass::TRUCK : ObjClass::CAR;
            o.score = 0.8f + n(0.03f);
            o.x = 12 + 11.0f * static_cast<float>(i) + 4 * std::sin(f / 7 + static_cast<float>(i)) + n(0.05f);
            o.y = static_cast<float>(i % 3 - 1) * 3.5f + n(0.03f);
            o.vx = 4.0f / 7 * std::cos(f / 7 + static_cast<float>(i)) + n(0.1f);
            o.vy = n(0.05f);
            o.ax = n(0.2f);
            o.sigma_x = 0.05f * o.x;
            o.ttc = o.vx < -0.2f ? o.x / -o.vx : kInf;
            o.age = f;
            o.in_path = i == 0;
            o.reliable = true;
            const float u = 580 + 900 * o.y / (o.x + 2), v = 437 + 900 * 1.3f / (o.x + 2), w = 900 * 1.8f / (o.x + 2);
            o.box = {u - w / 2 + n(0.5f), v - w * 0.8f + n(0.5f), u + w / 2 + n(0.5f), v + n(0.5f)};
            s.tracks.push_back(o);
        }
        if (cars_ > 0) { s.lead_id = 11; s.headway = s.tracks[0].x / s.ego.speed; }
        s.limit.kmh = 100; s.limit.confidence = 0.9f; s.limit.distance = 25 * f; s.limit.source = SignSource::CAMERA;
        s.perf.vision_fps = 10; s.perf.latency_ms = 90 + n(5);
        return s;
    }

    static GpsFix fix(double t) {
        GpsFix g;
        g.t = kStart + t;
        g.lat = kLat + t * 2e-4; g.lon = kLon + t * 1e-4;
        g.altitude = 520; g.speed = 25; g.heading = 0.6f; g.accuracy = 4; g.speed_accuracy = 0.3f;
        g.has_speed = g.has_heading = g.has_altitude = true;
        return g;
    }

    /// Writes the span with all sensors at their usual rates.
    void record(TripWriter& w, double seconds, double state_rate = 30, double from = 0) {
        long gps = static_cast<long>(from), imu = static_cast<long>(from * 100), baro = static_cast<long>(from * 10);
        for (long i = static_cast<long>(from * state_rate); i < static_cast<long>(seconds * state_rate); ++i) {
            const double t = static_cast<double>(i) / state_rate;
            w.state(at(t));
            for (; static_cast<double>(imu) / 100 <= t; ++imu)
                w.imu(kStart + static_cast<double>(imu) / 100, {n(0.3f), n(0.3f), -9.81f + n(0.3f)}, {n(0.01f), n(0.01f), n(0.01f)});
            for (; static_cast<double>(baro) / 10 <= t; ++baro) w.pressure(kStart + static_cast<double>(baro) / 10, 955.2f + n(0.02f));
            for (; static_cast<double>(gps) <= t; ++gps) w.gps(fix(static_cast<double>(gps)));
        }
    }

private:
    float n(float sigma) { return noise_ > 0 ? noise_ * sigma * normal_(random_) : 0; }
    LaneLine line(float c0, float confidence) {
        LaneLine l;
        l.c0 = c0 + n(0.03f); l.c1 = n(0.002f); l.c2 = 5e-5f + n(4e-5f); l.c3 = n(4e-7f);
        l.x_begin = 6; l.x_end = 60 + n(3);
        l.confidence = confidence;
        return l;
    }

    int   cars_;
    float noise_;
    std::mt19937 random_;
    std::normal_distribution<float> normal_{0, 1};
};

} // namespace samples

#endif
