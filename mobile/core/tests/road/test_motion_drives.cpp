/**
 * Replays recorded drives (tools/drive/prepare_drive.py) through MotionFilter
 * and compares with the car's own speed sensor and the surveyed height.
 *
 *   MILES_DRIVES=<folder with drives> test_motion_drives
 *
 * The recordings are too large for the repository; without them nothing is tested.
 * GPS gaps, late fixes, turned mounts and the barometer are added here.
 */
#include "check.hpp"
#include "test_motion_sim.hpp"
#include "test_motion_tables.hpp"
#include <cstdlib>
#include <filesystem>
#include <string>

using namespace miles;
using sim::Spread;
using recorded::Table;
using recorded::table;
using recorded::value;

namespace {

struct Recording {
    std::string name;
    Table imu, gps, speed, pose;
};

struct Change {
    double pitch = 0, roll = 0, yaw = 0;      ///< Turn of the mount [deg]
    double gap_from = 0, gap = 0;             ///< [s] after the start
    double stamp = 0, late = 0;               ///< GPS time stamps wrong by; delivered later by [s]
    bool   barometer = false, gps_height = true;
};

struct Result {
    Spread speed, share, gap_end, slope, standing, mount_pitch;
    int    stops = 0, missed = 0, false_stops = 0, moments = 0, slope_known = 0;
};

void replay(const Recording& r, size_t number, const Change& c, Result& out, float* pitch, float* roll) {
    const double t0 = r.imu.front()[0], from = t0 + c.gap_from, to = from + c.gap;
    std::mt19937 rng(static_cast<unsigned>(7 + number));
    auto noise = [&](double sigma) { return sigma * std::normal_distribution<double>()(rng); };
    const double cy = std::cos(sim::rad(c.yaw)), sy = std::sin(sim::rad(c.yaw)), cp = std::cos(sim::rad(c.pitch)),
                 sp = std::sin(sim::rad(c.pitch)), cr = std::cos(sim::rad(c.roll)), sr = std::sin(sim::rad(c.roll));
    auto turned = [&](double x, double y, double z) {
        const double x1 = cy * x + sy * y, y1 = cy * y - sy * x, x2 = cp * x1 + sp * z, z2 = cp * z - sp * x1;
        return Vec3{static_cast<float>(x2), static_cast<float>(cr * y1 + sr * z2), static_cast<float>(cr * z2 - sr * y1)};
    };

    MotionFilter f;
    size_t next_gps = 0;
    double next_press = t0, next_look = t0, weather = 0, cabin = 0;
    double stopped = -1, way = 0, last = t0;
    bool   seen = true, was_standing = false;
    struct Look { double way, height, slope; bool known; };
    std::vector<Look> looks;
    for (const auto& m : r.imu) {
        const double t = m[0], v = value(r.speed, t, 1);
        for (; next_gps < r.gps.size() && r.gps[next_gps][0] + c.late <= t; ++next_gps) {
            const auto& g = r.gps[next_gps];
            if (g.size() < 8 || (g[0] >= from && g[0] < to)) continue;
            GpsFix fix;
            fix.t = g[0] + c.stamp;
            fix.lat = g[1]; fix.lon = g[2];
            fix.speed = static_cast<float>(g[3]);
            fix.altitude = static_cast<float>(g[4]);
            fix.heading = static_cast<float>(g[5]);
            fix.accuracy = static_cast<float>(g[6]);
            fix.speed_accuracy = static_cast<float>(g[7]);
            fix.has_speed = true;
            fix.has_altitude = c.gps_height;
            fix.has_heading = fix.speed > 2;
            f.pushGps(fix);
        }
        if (c.barometer && t >= next_press) {
            // 0.12 hPa of noise, slow weather, doors or ventilation, wind around the car.
            next_press += 0.1;
            weather += noise(0.003);
            cabin += -0.05 * cabin + noise(0.05 * std::sqrt(0.1));
            const double door = t0 + 15 + static_cast<double>(number % 20);
            const double jump = (t > door ? 0.4 : 0) - (t > door + 20 ? 0.6 : 0), wind = -0.02 * 0.6 * v * v / 100;
            const double p = 1013.25 * std::pow(1 - value(r.pose, t, 3) / 44330.77, 5.255877);
            f.pushPressure(t, static_cast<float>(p + weather + cabin + jump + wind + noise(0.11)));
        }
        f.pushImu(t, turned(m[1], m[2], m[3]), turned(m[4], m[5], m[6]));

        const EgoMotion e = f.at(t);
        const bool stands = v < 0.02;
        if (stands && !was_standing) { stopped = t; seen = t - t0 < 4; out.stops += !seen; }
        if (stands && !seen && e.speed == 0) { out.standing.add(t - stopped); seen = true; }
        if (!stands && was_standing && !seen) { ++out.missed; seen = true; }
        was_standing = stands;
        if (t < next_look) continue;
        next_look += 0.05;
        way += v * (t - last);
        last = t;
        looks.push_back({way, value(r.pose, t, 3), e.slope, e.slope_valid});
        ++out.moments;
        if (std::isfinite(e.speed_sigma)) {
            out.speed.add(e.speed - v);
            out.share.add((e.speed - v) / e.speed_sigma);
            out.false_stops += e.speed == 0 && v > 0.5;
        }
        if (c.gap > 0 && t >= to - 0.1 && t < to - 0.045) out.gap_end.add(e.speed - v);
    }
    // Gradient over 4 s like tools/drive/evaluate.py.
    for (size_t i = 80; i < looks.size(); ++i) {
        const double d = looks[i].way - looks[i - 80].way;
        if (d < 25 || !looks[i].known) continue;
        double mean = 0;
        for (size_t k = i - 79; k <= i; ++k) mean += looks[k].slope / 80;
        out.slope.add(100 * (mean - (looks[i].height - looks[i - 80].height) / d));
        ++out.slope_known;
    }
    if (!f.mountAngles(*pitch, *roll)) *pitch = *roll = NAN;
}

Result all(const std::vector<Recording>& drives, const char* title, const std::vector<Change>& changes) {
    Result out;
    for (const Change& c : changes) for (size_t i = 0; i < drives.size(); ++i) {
        float p = 0, r = 0;
        replay(drives[i], i, c, out, &p, &r);
        // Mean direction of the camera against the movement, from the survey.
        Spread unused;
        std::vector<double> look;
        for (const auto& row : drives[i].pose) if (std::isfinite(row[1])) look.push_back(row[1]);
        if (look.size() < 100 || !std::isfinite(p) || c.yaw != 0) continue;
        std::nth_element(look.begin(), look.begin() + static_cast<long>(look.size() / 2), look.end());
        out.mount_pitch.add((p - look[look.size() / 2]) * 180 / sim::kPi - c.pitch);
    }
    std::printf("%-28s speed %.2f / %.2f m/s, sigma share %.2f / %.2f", title, out.speed.at(50), out.speed.at(95), out.share.at(68), out.share.at(95));
    if (out.gap_end.size()) std::printf(", end of gap %.2f / 75 %% %.2f / 90 %% %.2f", out.gap_end.at(50), out.gap_end.at(75), out.gap_end.at(90));
    if (out.slope.size()) std::printf(", gradient %.2f / %.2f points", out.slope.at(50), out.slope.at(95));
    std::printf(", stops %d after %.2f / %.2f s, missed %d, false %d\n", out.stops, out.standing.at(50), out.standing.at(100), out.missed, out.false_stops);
    return out;
}

Change gap(double from, double length, bool barometer = false) {
    Change c;
    c.gap_from = from;
    c.gap = length;
    c.barometer = barometer;
    return c;
}

std::vector<Change> gaps(double length, bool barometer = false) {
    std::vector<Change> r;
    for (double from : {12, 15, 18, 21, 24, 27}) r.push_back(gap(from, length, barometer));
    return r;
}

} // namespace

int main() {
    const char* folder = std::getenv("MILES_DRIVES");
    if (!folder) {
        std::printf("skipped: MILES_DRIVES is not set\n");
        return 0;
    }
    std::vector<Recording> drives;
    for (const auto& d : std::filesystem::directory_iterator(folder)) {
        const std::string p = d.path().string();
        Recording r{d.path().filename().string(), table(p + "/imu.csv"), table(p + "/gps.csv"), table(p + "/truth_speed.csv"), table(p + "/truth_pose.csv")};
        if (r.imu.size() > 1000 && r.speed.size() > 100 && r.pose.size() > 100) drives.push_back(std::move(r));
    }
    std::sort(drives.begin(), drives.end(), [](const Recording& a, const Recording& b) { return a.name < b.name; });
    std::printf("%zu drives\n", drives.size());
    CHECK(!drives.empty());

    Change c;
    Result r = all(drives, "as recorded", {c});
    CHECK(r.speed.at(50) < 0.3 && r.speed.at(95) < 1.0);
    CHECK(r.share.at(68) < 1.1 && r.share.at(95) < 2.0);
    CHECK(r.slope.at(50) < 1.5);
    CHECK(r.standing.at(100) < 1.0 && r.missed == 0 && r.false_stops == 0);
    CHECK(r.slope_known > r.moments / 2);
    std::printf("mount pitch against the survey: %.1f deg, at most %.1f\n", r.mount_pitch.at(50), r.mount_pitch.at(100));
    CHECK(r.mount_pitch.at(100) < 3);

    c.barometer = true;
    r = all(drives, "barometer", {c});
    CHECK(r.speed.at(50) < 0.3 && r.speed.at(95) < 1.0 && r.slope.at(50) < 0.7);
    c.gps_height = false;
    r = all(drives, "barometer, no GPS height", {c});
    CHECK(r.slope.at(50) < 0.7);
    c.barometer = false;
    r = all(drives, "no height at all", {c});
    CHECK(r.speed.at(95) < 1.0);

    r = all(drives, "10 s without GPS", gaps(10));
    CHECK(r.gap_end.at(50) < 1.0 && r.gap_end.at(90) < 2.5);
    r = all(drives, "30 s without GPS", gaps(30));
    CHECK(r.gap_end.at(75) < 3.0);
    CHECK(r.share.at(95) < 2.0);
    r = all(drives, "30 s without GPS, barometer", gaps(30, true));
    CHECK(r.gap_end.at(75) < 3.0);
    CHECK(r.share.at(95) < 2.5);
    r = all(drives, "one fix, then nothing", {gap(0.7, 60)});
    CHECK(r.share.at(95) < 2.5);

    for (double stamp : {-0.15, 0.2, 0.4}) {
        c = {};
        c.stamp = stamp;
        c.late = std::max(0.0, stamp) + 0.2;
        r = all(drives, ("GPS stamps off by " + std::to_string(stamp).substr(0, 5) + " s").c_str(), {c});
        CHECK(r.speed.at(50) < 0.3 && r.speed.at(95) < 1.0 && r.slope.at(50) < 1.5);
        CHECK(r.standing.at(100) < (stamp > 0.3 ? 1.3 : 1.0));
    }

    for (const Change& m : {Change{30, 0, 0}, Change{-20, 0, 0}, Change{0, 20, 0}, Change{25, 15, 12}, Change{-25, -20, -15}}) {
        r = all(drives, ("mount turned by " + std::to_string(int(m.pitch)) + " " + std::to_string(int(m.roll)) + " " + std::to_string(int(m.yaw))).c_str(), {m});
        CHECK(r.speed.at(50) < 0.3 && r.speed.at(95) < 1.0 && r.slope.at(50) < 1.5);
        CHECK(r.standing.at(100) < 1.0 && r.false_stops == 0);
        if (m.yaw == 0 && m.roll == 0) CHECK(r.mount_pitch.at(100) < 3);
    }
    return REPORT();
}
