#ifndef MILES_TOOLS_OFFROAD_FOLDER_HPP
#define MILES_TOOLS_OFFROAD_FOLDER_HPP

/**
 * A recorded drive as a list of samples in the order of their times. Reads the folders of the off-road recorder (accel.csv, gyro.csv,
 * gps.csv, pressure.csv, slam.csv, frames.csv) and measuring drives (imu.csv, gps.csv, baro.csv in pascal, frames.csv).
 */
#include "miles/slam.hpp"
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace folder {

/// A .csv file with a headline. Missing values and columns are nan.
struct Table {
    std::map<std::string, size_t> names;
    std::vector<std::vector<double>> rows;

    explicit Table(const std::string& path) {
        std::ifstream f(path);
        std::string line, cell;
        if (!std::getline(f, line)) return;
        for (std::stringstream s(line); std::getline(s, cell, ',');) {
            cell.erase(std::remove_if(cell.begin(), cell.end(), [](char c) { return c == '\r' || c == ' '; }), cell.end());
            names.emplace(cell, names.size());
        }
        while (std::getline(f, line)) {
            std::vector<double> r;
            for (std::stringstream s(line); std::getline(s, cell, ',');) {
                char* end = nullptr;
                const double v = std::strtod(cell.c_str(), &end);
                r.push_back(end == cell.c_str() ? NAN : v);
            }
            if (r.empty() || !std::isfinite(r[0])) continue;        // also the torn last line of a recording that was killed
            r.resize(names.size(), NAN);
            rows.push_back(std::move(r));
        }
    }
    bool has(const std::string& name) const { return names.count(name) > 0; }
    double get(size_t row, const std::string& name) const { const auto i = names.find(name); return i == names.end() ? NAN : rows[row][i->second]; }
    float  real(size_t row, const std::string& name) const { return static_cast<float>(get(row, name)); }
};

struct Sample {
    enum Kind { ACCEL, GYRO, GPS, AIR } kind;
    double t;
    miles::Vec3 v;
    miles::GpsFix fix;
    float hpa;
};
struct Frame { double t; float exposure, readout; };

struct Drive {
    std::vector<Sample> samples;
    std::vector<Frame>  frames;
    std::vector<miles::SlamPose> poses;

    bool read(const std::string& f) {
        const auto sensor = [&](const Table& t, Sample::Kind kind, const char* x, const char* y, const char* z) {
            for (size_t i = 0; i < t.rows.size(); ++i) samples.push_back({kind, t.rows[i][0], {t.real(i, x), t.real(i, y), t.real(i, z)}, {}, 0});
        };
        const Table imu(f + "/imu.csv");
        if (!imu.rows.empty()) { sensor(imu, Sample::ACCEL, "ax", "ay", "az"); sensor(imu, Sample::GYRO, "gx", "gy", "gz"); }
        else { sensor(Table(f + "/accel.csv"), Sample::ACCEL, "x", "y", "z"); sensor(Table(f + "/gyro.csv"), Sample::GYRO, "x", "y", "z"); }
        const Table gps(f + "/gps.csv");
        for (size_t i = 0; i < gps.rows.size(); ++i) {
            miles::GpsFix g;
            g.t = gps.rows[i][0];
            g.lat = gps.get(i, "lat"); g.lon = gps.get(i, "lon");
            g.speed = gps.real(i, "speed"); g.altitude = gps.real(i, "altitude"); g.heading = gps.real(i, "heading");
            g.accuracy = gps.real(i, "accuracy"); g.speed_accuracy = gps.real(i, "speed_accuracy");
            g.has_speed = std::isfinite(g.speed); g.has_altitude = std::isfinite(g.altitude); g.has_heading = std::isfinite(g.heading);
            if (!g.has_speed) g.speed = 0;
            samples.push_back({Sample::GPS, g.t, {}, g, 0});
        }
        for (const char* name : {"/pressure.csv", "/baro.csv"}) {
            const Table air(f + name);
            for (size_t i = 0; i < air.rows.size(); ++i) samples.push_back({Sample::AIR, air.rows[i][0], {}, {}, air.has("hpa") ? air.real(i, "hpa") : air.real(i, "pressure_pa") / 100});
        }
        std::stable_sort(samples.begin(), samples.end(), [](const Sample& a, const Sample& b) { return a.t < b.t; });
        const Table frame(f + "/frames.csv");
        for (size_t i = 0; i < frame.rows.size(); ++i) {
            const float e = frame.real(i, "exposure"), r = frame.real(i, "readout");
            frames.push_back({frame.rows[i][0], std::isfinite(e) ? e : 0, std::isfinite(r) ? r : 0});
        }
        return !samples.empty();
    }

    /// slam.csv of the recorder, or any track with t, x, y, z, qw, qx, qy, qz: then everything in it counts as TRACKING.
    bool readPoses(const std::string& path) {
        const Table s(path);
        const bool whole = s.has("state");
        double way = 0;
        for (size_t i = 0; i < s.rows.size(); ++i) {
            miles::SlamPose p;
            p.t = s.rows[i][0];
            p.state = whole ? static_cast<miles::SlamState>(std::clamp(static_cast<int>(s.get(i, "state")), 0, 4)) : miles::SlamState::TRACKING;
            p.piece = whole ? static_cast<uint32_t>(s.get(i, "piece")) : 0;
            const char* const axis[] = {"x", "y", "z"};
            const char* const turn[] = {"qw", "qx", "qy", "qz"};
            const char* const speed[] = {"vx", "vy", "vz"};
            double size = 0;
            for (size_t k = 0; k < 3; ++k) { p.place[k] = s.get(i, axis[k]); p.speed[k] = s.real(i, speed[k]); }
            for (size_t k = 0; k < 4; ++k) { p.turn[k] = s.get(i, turn[k]); size += p.turn[k] * p.turn[k]; }
            if (!std::isfinite(size) || size < 0.5 || !std::isfinite(p.place[0] + p.place[1] + p.place[2])) continue;
            for (double& v : p.turn) v /= std::sqrt(size);
            const auto known = [&](const char* name) { const float v = s.real(i, name); return std::isfinite(v) ? v : miles::kInf; };
            if (!poses.empty()) {
                const miles::SlamPose& b = poses.back();
                const double moved = std::hypot(p.place[0] - b.place[0], p.place[1] - b.place[1]), dt = p.t - b.t;
                if (p.piece == b.piece && p.state != miles::SlamState::LOST) way += moved;
                if (!whole && dt > 0) p.speed = {static_cast<float>(moved / dt), 0, 0};
                p.standing = dt > 0 && moved / dt < 0.05;
            } else if (!whole) p.speed = {};
            p.way = way;
            p.place_sigma = whole ? known("place_sigma") : static_cast<float>(0.3 + 0.03 * way);
            p.heading_sigma = whole ? known("heading_sigma") : static_cast<float>(0.01 + 0.0007 * (p.t - s.rows[0][0]));
            p.size_sigma = known("size_sigma");
            p.speed_sigma = p.tilt_sigma = p.state == miles::SlamState::TRACKING ? 0.15f : miles::kInf;
            p.tilt_sigma = p.state == miles::SlamState::TRACKING ? 0.015f : miles::kInf;
            poses.push_back(p);
        }
        return !poses.empty();
    }
    /// The stored pose at a time, nothing if there is none within 0.3 s.
    miles::SlamPose at(double t) const {
        auto i = std::lower_bound(poses.begin(), poses.end(), t, [](const miles::SlamPose& p, double v) { return p.t < v; });
        if (i == poses.end() || (i != poses.begin() && t - (i - 1)->t < i->t - t)) { if (i != poses.begin()) --i; }
        miles::SlamPose p;
        if (i != poses.end() && std::fabs(i->t - t) < 0.3) p = *i;
        p.t = t;
        return p;
    }
};

} // namespace folder

#endif
