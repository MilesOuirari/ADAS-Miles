/// The filter for the own movement on ground that no road has: steep, leaning, slow.
/// MILES_OFFROAD=<folder with recorded off-road drives> also replays those: there nobody has touched the camera.

#include "check.hpp"
#include "test_motion_sim.hpp"
#include "test_motion_tables.hpp"
#include "drive/mount_gravity.hpp"
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>

using namespace miles;
using namespace sim;

namespace {

/// How far a hill of this gradient bends the picture that the filter has of the phone.
struct Result { Spread slope, speed; double largest = 0; int lost = 0, others = 0; double mount = 0; };

/// Up and down again with 2 to 4 m/s, leaning to both sides on the way.
Result hills(bool on, double gradient, double lean, unsigned seed = 1) {
    Setup s;
    s.barometer = true;
    s.door = 0;
    s.seed = seed;
    s.vibration = 3;
    Drive d(s);
    d.accel = [](double t) { return t < 5 ? 0.0 : t < 8 ? 1.0 : 0.15 * std::sin(0.2 * t); };
    d.slope = [gradient](double way) { return way < 60 ? 0.0 : gradient * std::sin((way - 60) / 40); };
    MotionFilter f;
    f.setOffRoad(on);
    Result r;
    for (double t = 0; t < 400; t += 0.05) {
        // A car that leans and a phone that leans in the car feel the same.
        d.s.roll = t < 40 ? 0 : lean * std::sin(0.15 * (t - 40));
        d.run(f, t, [&](const Truth& w, const EgoMotion& e) {
            if (w.t < 60) return;
            r.speed.add(e.speed - w.speed);
            r.largest = std::max(r.largest, std::fabs(static_cast<double>(e.slope)));
            if (e.slope_valid) r.slope.add(100 * (e.slope - w.slope));
        });
    }
    uint32_t after = 0;
    for (MountTurn m; f.mountTurn(after, m); after = m.serial) (m.kind == MountTurn::Kind::LOST || m.kind == MountTurn::Kind::TURNED ? r.lost : r.others) += 1;
    float p = 0, q = 0;
    r.mount = f.mountAngles(p, q) ? std::fabs(p - s.pitch) : 9;
    std::printf("gradient %2.0f %%, leaning %2.0f deg, %s: speed %.2f / %.2f m/s, gradient %.1f / %.1f %%, up to %2.0f %%, mount off by %.1f deg, turned or lost %d times\n",
                100 * gradient, lean * 57.3, on ? "off-road" : "road    ", r.speed.at(50), r.speed.at(95), r.slope.at(50), r.slope.at(95), 100 * r.largest, r.mount * 57.3, r.lost);
    return r;
}

/// A hand that turns the phone is still noticed, also on bad ground.
void turnedByHand(double yaw) {
    Setup s;
    s.start_speed = 3;
    s.vibration = 3;
    Drive d(s);
    d.slope = [](double way) { return way < 60 ? 0.0 : 0.3 * std::sin((way - 60) / 40); };
    MotionFilter f;
    f.setOffRoad(true);
    const auto nothing = [](const Truth&, const EgoMotion&) {};
    d.run(f, 60, nothing);
    CHECK(f.mountTurns() == 0);
    for (int i = 1; i <= 35; ++i) { d.s.yaw = yaw * i / 35; d.run(f, 60 + 0.02 * i, nothing); }
    d.run(f, 90, nothing);
    int turned = 0;
    uint32_t after = 0;
    for (MountTurn m; f.mountTurn(after, m); after = m.serial) turned += m.kind == MountTurn::Kind::TURNED;
    CHECK(turned == 1);
}

/// The phone tips over at once, without a hand: both the filter and gravity must say so, with the same sign.
void tipped(double pitch, double roll) {
    Setup s;
    s.start_speed = 6;
    s.vibration = 3;
    Drive d(s);
    d.slope = [](double way) { return way < 60 ? 0.0 : 0.15 * std::sin((way - 60) / 40); };
    MotionFilter f;
    f.setOffRoad(true);
    MountGravity g;
    const auto run = [&](double until) {
        d.run(f, until, [](const Truth&, const EgoMotion&) {});
        // Gravity alone is enough here, the filter got the samples with everything else.
        const double p = d.s.pitch, r = d.s.roll;
        for (int i = 19; i >= 0; --i) g.add(until - 0.025 * i, {static_cast<float>(-9.8 * std::sin(p)), static_cast<float>(-9.8 * std::sin(r) * std::cos(p)), static_cast<float>(-9.8 * std::cos(r) * std::cos(p))});
    };
    const double p0 = s.pitch, r0 = s.roll;
    for (double t = 0.5; t <= 60; t += 0.5) run(t);
    for (int i = 1; i <= 15; ++i) { d.s.pitch = p0 + pitch * i / 15; d.s.roll = r0 + roll * i / 15; d.run(f, 60 + 0.02 * i, [](const Truth&, const EgoMotion&) {}); }
    for (double t = 60.5; t <= 85; t += 0.5) run(t);
    int asked = 0, yes = 0, against = 0;
    uint32_t after = 0;
    for (MountTurn m; f.mountTurn(after, m); after = m.serial) {
        if (m.kind != MountTurn::Kind::TURNED || !MountGravity::canTell(m)) continue;
        ++asked;
        yes += g.confirms(m);
        m.pitch = -m.pitch; m.roll = -m.roll;
        against += g.confirms(m);
    }
    std::printf("tipped by %3.0f and %3.0f deg: %d turns, confirmed %d\n", pitch * 57.3, roll * 57.3, asked, yes);
    CHECK(asked == 1 && yes == 1 && against == 0);
}

/// Switched on and off again, and the switch outlives reset(); otherwise the filter must not differ by one bit.
void switching() {
    Setup s;
    s.barometer = true;
    const auto record = [&](int way) {
        Drive d(s);
        d.accel = [](double t) { return t < 15 ? 1.2 : 0.3 * std::sin(t / 7); };
        d.slope = [](double x) { return 0.08 * std::sin(x / 300); };
        MotionFilter f;
        if (way == 1) { f.setOffRoad(true); f.setOffRoad(false); }
        if (way >= 2) f.setOffRoad(true);
        if (way == 3) f.reset();
        std::vector<EgoMotion> all;
        d.run(f, 90, [&](const Truth&, const EgoMotion& e) { all.push_back(e); });
        return all;
    };
    const auto same = [](const std::vector<EgoMotion>& a, const std::vector<EgoMotion>& b) {
        bool good = a.size() == b.size();
        for (size_t i = 0; good && i < a.size(); ++i)
            good = std::memcmp(&a[i].speed, &b[i].speed, sizeof(float)) == 0 && std::memcmp(&a[i].slope, &b[i].slope, sizeof(float)) == 0 &&
                   std::memcmp(&a[i].pitch_offset, &b[i].pitch_offset, sizeof(float)) == 0 && std::memcmp(&a[i].yaw_rate, &b[i].yaw_rate, sizeof(float)) == 0;
        return good;
    };
    const std::vector<EgoMotion> never = record(0), ended = record(1), on = record(2), again = record(3);
    CHECK(same(never, ended));
    CHECK(!same(never, on));
    CHECK(same(on, again));
}

/// How often the filter believes that the phone was turned, and how well it knows the speed.
void recordings(const std::string& folder) {
    for (const auto& d : std::filesystem::directory_iterator(folder)) {
        if (!d.is_directory() || !std::filesystem::exists(d.path() / "imu.csv")) continue;
        const std::string at = d.path().string();
        const auto imu = recorded::table(at + "/imu.csv"), gps = recorded::table(at + "/gps.csv"), speed = recorded::table(at + "/truth_speed.csv");
        for (const bool on : {false, true}) {
            MotionFilter f;
            f.setOffRoad(on);
            Spread off;
            MountGravity gravity;
            std::vector<MountTurn> doubted;
            size_t g = 0, v = 0;
            int kinds[4] = {}, unknown = 0, forgets = 0;
            uint32_t after = 0;
            for (const auto& r : imu) {
                const auto n = [&r](size_t k) { return static_cast<float>(r[k]); };
                f.pushImu(r[0], {n(1), n(2), n(3)}, {n(4), n(5), n(6)});
                for (; g < gps.size() && gps[g][0] <= r[0]; ++g) {
                    const auto& p = gps[g];
                    GpsFix x;
                    x.t = p[0]; x.lat = p[1]; x.lon = p[2];
                    x.speed = static_cast<float>(p[3]); x.altitude = static_cast<float>(p[4]); x.heading = static_cast<float>(p[5]);
                    x.accuracy = static_cast<float>(p[6]); x.speed_accuracy = static_cast<float>(p[7]);
                    x.has_speed = x.has_altitude = true;
                    x.has_heading = x.speed > 2;
                    f.pushGps(x);
                }
                for (; v < speed.size() && speed[v][0] <= r[0]; ++v) {
                    const EgoMotion e = f.at(speed[v][0]);
                    if (std::isfinite(e.speed_sigma)) off.add(e.speed - speed[v][1]); else ++unknown;
                }
                gravity.add(r[0], {n(1), n(2), n(3)});
                for (MountTurn m; f.mountTurn(after, m); after = m.serial) {
                    ++kinds[static_cast<size_t>(m.kind)];
                    if (m.kind != MountTurn::Kind::TURNED) continue;
                    if (MountGravity::canTell(m)) doubted.push_back(m); else ++forgets;
                }
                if (!doubted.empty() && r[0] > MountGravity::ready(doubted.front())) {
                    forgets += gravity.confirms(doubted.front());
                    doubted.erase(doubted.begin());
                }
            }
            std::printf("%-16s %s: %4.0f s, speed off by %.2f / %.2f m/s, unknown for %d of %zu, phone turned: maybe %d, turned %d, held %d, lost %d; turned for gravity too: %d\n",
                        d.path().filename().c_str(), on ? "off-road" : "road    ", imu.back()[0] - imu.front()[0], off.at(50), off.at(95), unknown, off.size() + unknown,
                        kinds[0], kinds[1], kinds[2], kinds[3], forgets);
            if (on) CHECK(forgets == 0);                      // HELD followed by LOST is not in there: see docs/offroad.md
        }
    }
}

} // namespace

int main() {
    switching();
    hills(false, 0.5, 0.35);                              // why the mode is needed; no promise
    for (const unsigned seed : {1u, 2u, 3u}) {
        Result r = hills(true, 0.5, 0.35, seed);          // 27 and 20 degrees
        CHECK(r.lost == 0);
        CHECK(r.largest > 0.42);                          // given out, not cut off
        CHECK(r.speed.at(95) < 0.5 && r.slope.at(50) < 6);
        CHECK(r.mount < rad(2));
    }
    hills(true, 0.1, 0.1);
    tipped(rad(12), 0);
    tipped(rad(-15), 0);
    tipped(0, rad(14));
    turnedByHand(rad(30));
    turnedByHand(rad(-25));
    if (const char* folder = std::getenv("MILES_OFFROAD")) recordings(folder);
    else std::printf("recorded off-road drives: skipped, MILES_OFFROAD is not set\n");
    return REPORT();
}
