/**
 * Tilt meter on recorded off-road drives with known lean.
 *
 *   MILES_OFFROAD=<folder with tartandrive_hill, fomo_quarry> test_tilt_drives
 *
 * The sensors of the hill drive have a wrong size of the turn rates (3 to 5 %), so it is harder than a phone should be. The constant
 * part of the difference is taken out: how the sensor sits against the surveyed axes is known to some tenths of a degree only.
 */
#include "check.hpp"
#include "miles/offroad.hpp"
#include "offroad/car.hpp"
#include "offroad/drives.hpp"

using namespace miles;
using car::Spread;
using car::kDegree;
using drives::Table;

namespace {

struct Lean { Spread side, nose, shown_side, shown_nose; double sure = 0; };

/// Difference to the truth without its middle value.
void centre(Spread& s, std::vector<double> v) {
    std::vector<double> w = v;
    std::nth_element(w.begin(), w.begin() + static_cast<std::ptrdiff_t>(w.size() / 2), w.end());
    for (const double x : v) s.add((x - w[w.size() / 2]) / kDegree);
}

Lean hill(const std::string& folder, bool gps, double from) {
    const Table imu = drives::table(folder + "/imu_raw.csv"), fixes = drives::table(folder + "/gps.csv"), truth = drives::table(folder + "/truth_pose.csv");
    TiltMeter m;
    std::vector<double> e[4];
    size_t next = 0;
    int known = 0, all = 0;
    const double begin = std::max(from, imu.front()[0]);        // without GPS nothing is shown before the first 10 s have passed
    for (const auto& r : imu) {
        const double t = r[0];
        if (t < from) continue;
        for (; next < fixes.size() && fixes[next][0] <= t; ++next) {
            if (!gps || fixes[next][0] < from) continue;
            GpsFix f;
            f.t = fixes[next][0]; f.lat = fixes[next][1]; f.lon = fixes[next][2];
            f.speed = static_cast<float>(fixes[next][3]); f.has_speed = true;
            m.gps(f);
        }
        m.gyro(t, {static_cast<float>(r[4]), static_cast<float>(r[5]), static_cast<float>(r[6])});
        m.accel(t, {static_cast<float>(r[1]), static_cast<float>(r[2]), static_cast<float>(r[3])});
        if (t < begin + 10) continue;
        // True axes: q turns the sensor into east, north, up. Up seen from the sensor:
        double q[4];
        for (size_t i = 0; i < 4; ++i) q[i] = drives::at(truth, t, 7 + i);
        const double n = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
        for (double& v : q) v /= n;
        const double ux = 2 * (q[1] * q[3] - q[0] * q[2]), uy = 2 * (q[2] * q[3] + q[0] * q[1]), uz = 1 - 2 * (q[1] * q[1] + q[2] * q[2]);
        const double side = std::atan2(-uy, -uz), nose = std::asin(ux);
        const SlamPose p = m.held(t);
        const auto axes = bodyAxes(p);
        e[0].push_back(std::atan2(axes[1][2], axes[2][2]) - side);
        e[1].push_back(std::asin(std::clamp(-axes[0][2], -1.0, 1.0)) - nose);
        const Tilt shown = m.at(t);
        e[2].push_back(static_cast<double>(shown.side) - side);
        e[3].push_back(static_cast<double>(shown.nose) - nose);
        ++all;
        known += shown.sigma < 0.1f;
    }
    Lean l;
    centre(l.side, e[0]); centre(l.nose, e[1]); centre(l.shown_side, e[2]); centre(l.shown_nose, e[3]);
    l.sure = all ? static_cast<double>(known) / all : 0;
    return l;
}

} // namespace

int main() {
    const char* folder = drives::folder();
    if (!folder) return 0;
    const std::string place = folder;
    for (const bool gps : {true, false}) {
        Spread s50, s90, n50, n90;
        for (const double from : {0.0, 10.0, 20.0, 30.0, 40.0}) {
            Lean l = hill(place + "/tartandrive_hill", gps, from);
            CHECK(l.side.v.size() > 5000 && l.sure > 0.999);
            std::printf("hill from %2.0f s, GPS speed %-3s: sideways %.2f / %.2f / %.2f  nose %.2f / %.2f / %.2f   as shown %.2f / %.2f  %.2f / %.2f deg\n", from, gps ? "on" : "off",
                        l.side.at(.5), l.side.at(.9), l.side.at(.99), l.nose.at(.5), l.nose.at(.9), l.nose.at(.99), l.shown_side.at(.5), l.shown_side.at(.9), l.shown_nose.at(.5), l.shown_nose.at(.9));
            s50.add(l.side.at(.5)); s90.add(l.side.at(.9)); n50.add(l.nose.at(.5)); n90.add(l.nose.at(.9));
        }
        std::printf("   middle of 5 starts: sideways %.2f / %.2f, nose %.2f / %.2f\n", s50.at(.5), s90.at(.5), n50.at(.5), n90.at(.5));
        CHECK(s50.at(.5) <= (gps ? 0.8 : 1.0) && s90.at(.5) <= (gps ? 1.8 : 3.0));
        CHECK(n50.at(.5) <= (gps ? 0.6 : 1.0) && n90.at(.5) <= (gps ? 1.5 : 3.0));
    }
    {   // Standing or not, against the surveyed speed of the quarry.
        const Table imu = drives::table(place + "/fomo_quarry/imu.csv"), speed = drives::table(place + "/fomo_quarry/truth_speed.csv"), fixes = drives::table(place + "/fomo_quarry/gps.csv");
        for (const bool gps : {true, false}) {
            TiltMeter m;
            size_t next = 0;
            int stands = 0, found = 0, wrong = 0, moves = 0;
            for (size_t i = 0; i < imu.size(); ++i) {
                const auto& r = imu[i];
                for (; gps && next < fixes.size() && fixes[next][0] <= r[0]; ++next) {
                    GpsFix f;
                    f.t = fixes[next][0]; f.speed = static_cast<float>(fixes[next][3]); f.has_speed = true;
                    m.gps(f);
                }
                m.gyro(r[0], {static_cast<float>(r[4]), static_cast<float>(r[5]), static_cast<float>(r[6])});
                m.accel(r[0], {static_cast<float>(r[1]), static_cast<float>(r[2]), static_cast<float>(r[3])});
                if (i % 20) continue;
                double least = 1e9, most = 0;
                for (double d = -1; d <= 0; d += 0.1) { const double v = drives::at(speed, r[0] + d, 1); least = std::min(least, v); most = std::max(most, v); }
                const bool says = m.held(r[0]).standing;
                if (most < 0.1) { ++stands; found += says; }
                if (least > 0.3) { ++moves; wrong += says; }
            }
            std::printf("quarry, GPS %-3s: standing found %d of %d, moving taken for standing %d of %d; offset %.3f %.3f %.3f deg/s\n", gps ? "on" : "off", found, stands, wrong, moves,
                        static_cast<double>(m.offset().x) / kDegree, static_cast<double>(m.offset().y) / kDegree, static_cast<double>(m.offset().z) / kDegree);
            CHECK(wrong * 200 <= moves);
        }
    }
    return REPORT();
}
