#ifndef MILES_TESTS_TERRAIN_DRIVE_HPP
#define MILES_TESTS_TERRAIN_DRIVE_HPP

/// @file terrain_drive.hpp  Reads what tools/offroad/prepare_terrain.py makes of a recorded drive.
#include "miles/terrain.hpp"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace recorded {

using namespace miles;

inline std::vector<std::vector<double>> table(const std::string& path) {
    std::vector<std::vector<double>> rows;
    std::ifstream file(path);
    std::string line;
    std::getline(file, line);                      // names
    while (std::getline(file, line)) {
        std::vector<double> row;
        std::stringstream parts(line);
        for (std::string v; std::getline(parts, v, ',');) row.push_back(std::strtod(v.c_str(), nullptr));
        rows.push_back(std::move(row));
    }
    return rows;
}

/// 68 %, 50 % ... of the sizes of some errors.
inline float part(std::vector<float> e, double share) {
    if (e.empty()) return NAN;
    for (float& v : e) v = std::fabs(v);
    const auto at = e.begin() + static_cast<long>(std::min(share * static_cast<double>(e.size()), static_cast<double>(e.size()) - 1));
    std::nth_element(e.begin(), at, e.end());
    return *at;
}
inline float middle(std::vector<float> e) {
    if (e.empty()) return NAN;
    const auto at = e.begin() + static_cast<long>(e.size() / 2);
    std::nth_element(e.begin(), at, e.end());
    return *at;
}

struct Drive {
    std::vector<SlamView>   views;                 ///< One per key picture, 5 per second
    std::vector<float>      true_up;               ///< True height of the lens at each of them [m]
    std::vector<GroundLook> looks;                 ///< 2.5 per second
    std::vector<size_t>     view_of;               ///< For each look
    float lens_height = 0;
    Vec3  drives;                                  ///< Mean direction in which the car moves, body axes

    bool read(const std::string& folder) {
        const auto camera = table(folder + "/camera.csv"), poses = table(folder + "/poses.csv"), points = table(folder + "/points.csv");
        std::ifstream file(folder + "/looks.bin", std::ios::binary);
        char magic[8] = {};
        if (camera.empty() || poses.size() < 10 || !file.read(magic, 8) || std::string(magic, 8) != "TERLOOK1") return false;
        const auto& c = camera[0];
        lens_height = static_cast<float>(c[9]);
        double way = 0, ax = 0, ay = 0, az = 0;
        size_t next = 0;
        for (const auto& p : poses) {
            SlamView v;
            const auto f = [](double x) { return static_cast<float>(x); };
            v.cam = {static_cast<int>(c[0]), static_cast<int>(c[1]), f(c[2]), f(c[3]), f(c[4]), f(c[5])};
            v.turn = {f(c[6]), f(c[7]), f(c[8])};
            v.lens_height = lens_height;
            v.pose.t = p[0];
            v.pose.state = SlamState::TRACKING;
            v.pose.place = {p[1], p[2], p[3]};
            v.pose.turn = {p[4], p[5], p[6], p[7]};
            v.pose.speed = {f(p[8]), f(p[9]), f(p[10])};
            if (!views.empty()) way += std::hypot(p[1] - views.back().pose.place[0], p[2] - views.back().pose.place[1]);
            v.pose.way = way;
            const double speed = std::hypot(p[8], p[9], p[10]);
            if (speed > 1) { ax += p[8] / speed; ay += p[9] / speed; az += p[10] / speed; }
            for (; next < points.size() && points[next][0] < p[0] + 1e-3; ++next) {
                const auto& q = points[next];
                if (q[0] > p[0] - 1e-3) v.points.push_back({f(q[1]), f(q[2]), f(q[3]), f(q[4])});
            }
            views.push_back(std::move(v));
            true_up.push_back(static_cast<float>(p[11]));
        }
        const double a = std::hypot(ax, ay, az);
        drives = {static_cast<float>(ax / a), static_cast<float>(ay / a), static_cast<float>(az / a)};
        while (true) {
            GroundLook l;
            int32_t size[2];
            float low = 0, step = 0;
            if (!file.read(reinterpret_cast<char*>(&l.t), 8) || !file.read(reinterpret_cast<char*>(&l.area), 16) || !file.read(reinterpret_cast<char*>(size), 8) ||
                !file.read(reinterpret_cast<char*>(&low), 4) || !file.read(reinterpret_cast<char*>(&step), 4)) break;
            l.depth_columns = size[0];
            l.depth_rows = size[1];
            std::vector<uint16_t> packed(static_cast<size_t>(size[0]) * static_cast<size_t>(size[1]));
            if (!file.read(reinterpret_cast<char*>(packed.data()), static_cast<std::streamsize>(packed.size() * 2))) return false;
            for (const uint16_t v : packed) l.depth.push_back(low + step * static_cast<float>(v));
            for (size_t i = 0; i < views.size(); ++i) if (std::fabs(views[i].pose.t - l.t) < 1e-3) { view_of.push_back(i); looks.push_back(std::move(l)); break; }
        }
        return !looks.empty();
    }
};

/// The ground under the lens, seen from the lens: along the down axis of the CAR, in level axes [m].
inline std::array<double, 3> toGround(const SlamPose& pose, const Vec3& drives, float lens_height) {
    const auto axes = bodyAxes(pose);
    const double f[3] = {drives.x, drives.y, drives.z}, side = std::sqrt(1 - f[1] * f[1]);
    const double r[3] = {-f[1] * f[0] / side, side, -f[1] * f[2] / side};
    const double d[3] = {f[1] * r[2] - f[2] * r[1], f[2] * r[0] - f[0] * r[2], f[0] * r[1] - f[1] * r[0]};
    std::array<double, 3> out{};
    for (size_t i = 0; i < 3; ++i) out[i] = static_cast<double>(lens_height) * (d[0] * axes[0][i] + d[1] * axes[1][i] + d[2] * axes[2][i]);
    return out;
}

/// Where the wheels were, every 0.25 m.
struct Wheel { double x = 0, y = 0, up = 0, way = 0, t = 0; };
inline std::vector<Wheel> wheelLine(const Drive& d) {
    std::vector<Wheel> line;
    double next = 0;
    for (size_t i = 1; i < d.views.size(); ++i) {
        const SlamPose &a = d.views[i - 1].pose, &b = d.views[i].pose;
        const auto ga = toGround(a, d.drives, d.lens_height), gb = toGround(b, d.drives, d.lens_height);
        for (; next <= b.way && b.way > a.way; next += 0.25) {
            const double s = (next - a.way) / (b.way - a.way);
            const auto mean = [&](double p, double q) { return p + s * (q - p); };
            line.push_back({mean(a.place[0] + ga[0], b.place[0] + gb[0]), mean(a.place[1] + ga[1], b.place[1] + gb[1]),
                            -mean(a.place[2] + ga[2], b.place[2] + gb[2]), next, mean(a.t, b.t)});
        }
    }
    return line;
}

} // namespace recorded

#endif
