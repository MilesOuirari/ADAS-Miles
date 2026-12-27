#include "check.hpp"
#include "test_motion_sim.hpp"
#include <chrono>
#include <cstdlib>
#include <new>

using namespace miles;
using namespace sim;

// Counts memory requests: the filter must not make any while driving.
static long g_requests = 0;
void* operator new(std::size_t n) {
    ++g_requests;
    if (void* p = std::malloc(n)) return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }

namespace {

/// Smooth traffic between about 10 and 30 m/s on a hilly road with bends.
void country(Drive& d) {
    d.accel = [&d](double t) { return std::clamp(0.4 * (20 + 7 * std::sin(t / 37) + 3 * std::sin(t / 11) - d.now.speed), -3.0, 2.0); };
    d.turn  = [](double t) { return 0.06 * std::sin(t / 17); };
    d.slope = [](double x) { return 0.03 * std::sin(x / 500) + 0.015 * std::sin(x / 170); };
}

bool sane(const EgoMotion& e) {
    for (float v : {e.speed, e.accel, e.lateral, e.yaw_rate, e.pitch_offset, e.slope, e.altitude, e.heading})
        if (!std::isfinite(v)) return false;
    return !std::isnan(e.speed_sigma) && e.speed_sigma > 0 && e.speed >= 0 && std::isfinite(e.lat) && std::isfinite(e.lon) &&
           !std::isnan(e.gps_accuracy) && std::fabs(e.pitch_offset) <= 0.1001f && std::fabs(e.slope) <= 0.4001f && e.heading >= 0 && e.heading < 6.2832f;
}

void nothingKnown() {
    MotionFilter f;
    EgoMotion e = f.at(5);
    CHECK(e.t == 5 && e.speed == 0 && std::isinf(e.speed_sigma) && !e.gps_ok && !e.slope_valid);
    float p = 9, r = 9;
    CHECK(!f.mountAngles(p, r));
    // Inertial samples alone do not tell the speed of a moving car.
    Setup s;
    s.start_speed = 20;
    Drive d(s);
    country(d);
    d.gps_on = [](double) { return false; };
    int known = 0;
    d.run(f, 20, [&](const Truth&, const EgoMotion& m) { known += std::isfinite(m.speed_sigma); });
    CHECK(known == 0);
}

void speedAndGradient(double pitch, double roll, double yaw, bool barometer, double rate, double lag) {
    Setup s;
    s.pitch = pitch; s.roll = roll; s.yaw = yaw;
    s.barometer = barometer;
    s.rate = rate;
    s.gps_lag = lag;
    Drive d(s);
    country(d);
    MotionFilter f;
    Spread speed, share, accel, lateral, yaw_rate, slope, heading;
    int samples = 0, valid = 0, bad = 0, sign = 0;
    d.run(f, 300, [&](const Truth& w, const EgoMotion& e) {
        bad += !sane(e);
        if (w.t < 15) return;
        ++samples;
        speed.add(e.speed - w.speed);
        share.add((e.speed - w.speed) / e.speed_sigma);
        accel.add(e.accel - w.accel);
        lateral.add(e.lateral - w.speed * w.yaw_rate);
        yaw_rate.add(e.yaw_rate - w.yaw_rate);
        heading.add(std::remainder(e.heading - w.heading, 2 * kPi));
        if (w.speed * w.yaw_rate > 0.5) sign += e.lateral > 0 ? 1 : -1000;
        valid += e.slope_valid;
        if (e.slope_valid && w.t > 60) slope.add(100 * (e.slope - w.slope));
    });
    std::printf("mount %+.0f %+.0f %+.0f deg, %s, %.0f Hz, lag %.2f s: speed %.2f / %.2f m/s, sigma share %.2f / %.2f, accel %.2f, lateral %.2f, "
                "gradient %.2f / %.2f %%, known %d %%\n", pitch * 57.3, roll * 57.3, yaw * 57.3, barometer ? "barometer" : "GPS height", rate, lag,
                speed.at(50), speed.at(95), share.at(68), share.at(95), accel.at(95), lateral.at(95), slope.at(50), slope.at(95), 100 * valid / samples);
    CHECK(bad == 0);
    CHECK(speed.at(50) < 0.2 && speed.at(95) < 0.6);
    CHECK(share.at(95) < 2 && share.at(68) > 0.2);       // Honest, but not timid
    CHECK(accel.at(95) < 0.6);
    CHECK(lateral.at(95) < 0.5);
    CHECK(yaw_rate.at(95) < 0.012);
    CHECK(heading.at(95) < 0.05);
    CHECK(sign > 0);
    CHECK(valid > samples * 7 / 10);
    CHECK(slope.at(50) < (barometer ? 0.7 : 1.0) && slope.at(95) < 2.5);
    float p = 0, r = 0;
    CHECK(f.mountAngles(p, r));
    NEAR(p, pitch, rad(2));                              // The accelerometer offset alone makes 0.6
    NEAR(r, roll, rad(2));
}

/// The barometer as the only height, with doors, windows and tunnel entries.
void barometerAlone(double door) {
    Setup s;
    s.barometer = true;
    s.gps_height = false;
    s.door = door;
    Drive d(s);
    country(d);
    MotionFilter f;
    Spread slope, climbed;
    int samples = 0, valid = 0;
    double own = 0, height = 0;
    d.run(f, 200, [&](const Truth& w, const EgoMotion& e) {
        if (w.t < 30) return;
        if (++samples % 200 == 1) {                      // Height gained in 10 s
            if (samples > 1) climbed.add((e.altitude - own) - (w.height - height));
            own = e.altitude;
            height = w.height;
        }
        valid += e.slope_valid;
        if (e.slope_valid) slope.add(100 * (e.slope - w.slope));
    });
    std::printf("barometer alone, steps of %.1f hPa: gradient %.2f / %.2f %%, height gained in 10 s within %.1f m\n",
                door, slope.at(50), slope.at(95), climbed.at(50));
    CHECK(slope.at(50) < 0.7 && slope.at(95) < 2);
    CHECK(climbed.at(50) < 1.5);
    CHECK(valid > samples * 8 / 10);
}

/// GPS that is always stamped too late must not drag the speed behind.
void stopAndGo(double lag) {
    Setup s;
    s.start_speed = 10;
    s.gps_lag = lag;
    Drive d(s);
    d.accel = [&](double t) { return d.now.speed < 3 ? 1.0 : std::fmod(t, 8) < 4 ? -2.4 : 2.4; };
    MotionFilter f;
    Spread speed;
    d.run(f, 240, [&](const Truth& w, const EgoMotion& e) { if (w.t > 60) speed.add(e.speed - w.speed); });
    std::printf("stop and go, stamps %.1f s late: speed %.2f / %.2f m/s\n", lag, speed.at(50), speed.at(95));
    CHECK(speed.at(50) < 0.2 && speed.at(95) < 0.55);
}

/// After minutes the offset of the accelerometer is known and tunnels are safe.
void longTunnel() {
    Spread end;
    for (unsigned seed = 1; seed <= 12; ++seed) {
        Setup s;
        s.seed = seed;
        s.start_speed = 20;
        s.accel_bias = {0.2f, 0.1f, seed % 2 ? 0.2f : -0.2f};
        s.pitch = seed % 3 ? 0.3 : -0.1;
        Drive d(s);
        country(d);
        const double from = 400 + 10 * seed;
        d.gps_on = [&](double t) { return t < from; };
        MotionFilter f;
        d.run(f, from, [](const Truth&, const EgoMotion&) {});
        d.run(f, from + 60, [&](const Truth& w, const EgoMotion& e) { if (w.t > from + 59.92) end.add(e.speed - w.speed); });
    }
    std::printf("60 s tunnel after minutes, offset 0.2 m/s2: %.2f / %.2f m/s\n", end.at(50), end.at(90));
    CHECK(end.at(50) < 3 && end.at(90) < 6);
}

void tunnel(bool barometer, double length, double limit) {
    Spread end, share;
    bool grew = true, back = true, moved = true;
    for (unsigned seed = 1; seed <= 12; ++seed) {
        Setup s;
        s.seed = seed;
        s.barometer = barometer;
        s.start_speed = 20;
        Drive d(s);
        country(d);
        const double from = 90 + seed;
        d.gps_on = [&](double t) { return t < from || t > from + length; };
        MotionFilter f;
        float before = 0, last = 0;
        double lat = 0;
        d.run(f, from + length + 6, [&](const Truth& w, const EgoMotion& e) {
            if (std::fabs(w.t - from) < 0.03) { before = e.speed_sigma; lat = e.lat; }
            if (std::fabs(w.t - from - length + 0.2) < 0.03) {
                end.add(e.speed - w.speed);
                share.add((e.speed - w.speed) / e.speed_sigma);
                last = e.speed_sigma;
                moved = moved && !e.gps_ok && std::fabs(e.lat - lat) > 0 && e.gps_accuracy > 5;
            }
            if (w.t > from + length + 5) back = back && e.gps_ok && std::fabs(e.speed - w.speed) < 1;
        });
        grew = grew && last > 1.5f * before;
    }
    std::printf("%.0f s without GPS%s: %.2f / %.2f m/s, sigma share 95 %% %.2f\n", length, barometer ? ", barometer" : "", end.at(50), end.at(100), share.at(95));
    CHECK(end.at(50) < limit && end.at(90) < 2 * limit);
    CHECK(share.at(90) < 2.2);
    CHECK(grew && back && moved);
}

/// Stops at lights again and again; the engine of a parked car shakes the phone.
void trafficLights(double idle, bool gps) {
    Setup s;
    Drive d(s);
    d.accel = [&](double t) {
        const double p = std::fmod(t, 60);
        return p < 10 ? 1.4 : p < 30 ? 0 : -1.9;
    };
    d.blow = [&](double t) { return d.now.speed == 0 ? idle * std::sin(2 * kPi * 23 * t) : 0; };
    if (!gps) d.gps_on = [](double t) { return t < 60; };
    MotionFilter f;
    double stopped = -1, left = -1;
    Spread enter, leave;
    int drift = 0, wrong = 0;
    d.run(f, 600, [&](const Truth& w, const EgoMotion& e) {
        if (w.t < 60) return;
        if (w.speed == 0) {
            if (stopped < 0) stopped = w.t;
            if (e.speed == 0 && left != -2) { enter.add(w.t - stopped); left = -2; }
            if (w.t - stopped > (gps ? 1.0 : 5.0)) drift += e.speed != 0 || e.speed_sigma > 0.1f || e.accel != 0;
        } else {
            if (left == -2) left = w.t;
            if (left > 0 && e.speed > 0) { leave.add(w.t - left); left = -1; }
            stopped = -1;
            wrong += w.speed > 1.5 && e.speed == 0;
        }
    });
    std::printf("traffic lights, idle %.1f m/s2%s: standing after %.2f / %.2f s, moving after %.2f / %.2f s\n", idle, gps ? "" : ", no GPS",
                enter.at(50), enter.at(100), leave.at(50), leave.at(100));
    CHECK(enter.size() >= 8);
    CHECK(enter.at(100) < (gps ? 1.0 : 5.0));
    CHECK(leave.at(100) < 1.0);
    CHECK(drift == 0);
    CHECK(wrong == 0);
}

/// The camera turns the horizon with this angle, so sign and timing count.
void bodyPitch() {
    Setup s;
    s.pitch = 0.2;
    s.start_speed = 20;
    s.vibration = 0.3;
    Drive d(s);
    d.accel = [&](double t) { const double p = std::fmod(t, 9); return p < 1.2 ? -5.0 : p < 5.5 ? 1.4 : 0.0; };
    MotionFilter f;
    std::vector<double> truth, seen;
    double deepest = 0;
    d.run(f, 100, [&](const Truth& w, const EgoMotion& e) {
        if (w.t < 30) return;
        truth.push_back(w.body);
        seen.push_back(e.pitch_offset);
        if (w.body > 0.02) deepest = std::max(deepest, double(e.pitch_offset));
    });
    auto likeness = [&](int shift) {                     // Correlation with the truth `shift` pictures ago
        double a = 0, b = 0, aa = 0, bb = 0, ab = 0;
        const size_t n = truth.size() - 20;
        for (size_t i = 10; i < n + 10; ++i) {
            const double x = truth[i - static_cast<size_t>(shift + 5) + 5], y = seen[i];
            a += x; b += y; aa += x * x; bb += y * y; ab += x * y;
        }
        const double m = static_cast<double>(n);
        return (ab - a * b / m) / std::sqrt((aa - a * a / m) * (bb - b * b / m));
    };
    std::printf("body pitch: likeness now %.3f, one picture late %.3f, two %.3f, deepest %.4f\n", likeness(0), likeness(1), likeness(2), deepest);
    CHECK(likeness(0) > 0.93);
    CHECK(likeness(0) > likeness(1));
    CHECK(deepest > 0.015);                              // Nose down is positive
}

void badTimes() {
    // Swapped, doubled and missing samples.
    Setup s;
    s.start_speed = 20;
    Drive d(s);
    country(d);
    std::mt19937 dice(3);
    double sent = 0;
    d.imu_on = [&](double t) {                           // 20 % lost, holes of 0.6 s
        if (dice() % 10 < 2 || std::fmod(t, 20) > 19.4) return false;
        sent = t;
        return true;
    };
    MotionFilter f;
    Spread speed;
    int bad = 0;
    d.run(f, 200, [&](const Truth& w, const EgoMotion& e) {
        bad += !sane(e);
        f.pushImu(sent - 0.012, {0, 0, -9.8f}, {});      // Late
        f.pushImu(sent, {30, 30, 30}, {5, 5, 5});        // Same stamp again
        if (w.t > 15) speed.add(e.speed - w.speed);
    });
    std::printf("damaged stream: speed %.2f / %.2f m/s\n", speed.at(50), speed.at(95));
    CHECK(bad == 0);
    CHECK(speed.at(50) < 0.3 && speed.at(95) < 1.0);

    // One sample from a wrong clock changes nothing.
    const EgoMotion before = f.at(d.now.t);
    f.pushImu(d.now.t + 5000, {0, 0, -9.8f}, {});
    NEAR(f.at(d.now.t).speed, before.speed, 1e-6);
    GpsFix wrong;
    wrong.t = d.now.t + 5000;
    wrong.lat = 50; wrong.lon = 8; wrong.has_speed = true; wrong.speed = 90; wrong.accuracy = 3; wrong.speed_accuracy = 0.1f;
    f.pushImu(d.now.t + 0.01, {0, 0, -9.8f}, {});
    f.pushGps(wrong);
    NEAR(f.at(d.now.t).speed, before.speed, 0.3);
}

/// Blows run into the limit of the sensor on one side first. With a steep mount
/// their rest would look like braking.
void kerbs(double pitch) {
    Setup s;
    s.start_speed = 15;
    s.pitch = pitch;
    s.range = 39;                                        // Clips at 4 g
    Drive d(s);
    country(d);
    d.blow = [](double t) { const double p = std::fmod(t, 5); return p < 0.04 ? -90.0 : p < 0.16 ? 30.0 : 0.0; };   // Together zero
    MotionFilter f;
    Spread speed, slope;
    d.run(f, 200, [&](const Truth& w, const EgoMotion& e) {
        if (w.t < 15) return;
        speed.add(e.speed - w.speed);
        if (e.slope_valid) slope.add(100 * (e.slope - w.slope));
    });
    std::printf("kerbs, camera %.0f deg down: speed %.2f / %.2f m/s, gradient %.2f %%\n", pitch * 57.3, speed.at(50), speed.at(95), slope.at(50));
    CHECK(speed.at(50) < 0.15 && speed.at(95) < 0.4);
    CHECK(slope.at(50) < 1.2);
}

/// The phone falls off, tumbles through the car and is put back.
void phoneFalls() {
    Setup s;
    s.start_speed = 20;
    Drive d(s);
    country(d);
    MotionFilter f;
    d.run(f, 60, [](const Truth&, const EgoMotion&) {});
    int bad = 0;
    d.imu_on = [&](double t) {
        if (t > 64) return true;
        const float a = static_cast<float>(16 * t);
        f.pushImu(t, {9.8f * std::sin(a), 3 * std::cos(3 * a), -9.8f * std::cos(a)}, {4, 16, -6});
        bad += !sane(f.at(t));
        return false;
    };
    Spread speed;
    d.run(f, 140, [&](const Truth& w, const EgoMotion& e) { bad += !sane(e); if (w.t > 75) speed.add(e.speed - w.speed); });
    std::printf("phone fell: speed %.2f / %.2f m/s after 10 s\n", speed.at(50), speed.at(95));
    CHECK(bad == 0);
    CHECK(speed.at(95) < 1.0);

    // Every kind of tumbling, and no GPS that would help.
    std::mt19937 dice(11);
    std::uniform_real_distribution<float> any(-1, 1);
    int stuck = 0;
    for (int i = 0; i < 300; ++i) {
        MotionFilter g;
        const Vec3 spin{35 * any(dice), 35 * any(dice), 35 * any(dice)}, pull{40 * any(dice), 40 * any(dice), 40 * any(dice)};
        double t = 100;
        auto rest = [&](double until) { for (; t < until; t += 0.01) g.pushImu(t, {0.5f, 0, -9.8f}, {}); };
        rest(108);
        for (; t < 111; t += 0.01) { g.pushImu(t, pull, spin); bad += !sane(g.at(t)); }
        rest(125);
        const EgoMotion e = g.at(t);
        bad += !sane(e);
        stuck += e.speed != 0 || e.speed_sigma > 1;      // Lies still for long, so it stands again
    }
    CHECK(bad == 0);
    CHECK(stuck == 0);

    // Tipped over while driving and back again: right again within seconds.
    double longest = 0;
    for (unsigned i = 0; i < 200; ++i) {
        Setup r;
        r.seed = i;
        r.rate = 50;
        r.start_speed = 20;
        Drive again(r);
        again.turn = [](double t) { return 0.05 * std::sin(t / 9); };
        MotionFilter g;
        const Vec3 spin{1.5f * any(dice), 6 * any(dice), 1.5f * any(dice)};
        const double back = 20.4 + 1.2 * std::fabs(any(dice));
        again.imu_on = [&](double t) {
            if (t < 20 || t > back) return true;
            g.pushImu(t, {0, 0, -9.8f}, spin);
            return false;
        };
        double wrong = 0;
        again.run(g, 45, [&](const Truth& w, const EgoMotion& e) {
            if (w.t > back + 1 && std::isfinite(e.speed_sigma) && std::fabs(e.speed - w.speed) > 3 * e.speed_sigma + 1) wrong += 0.05;
            if (w.t > 40 && std::fabs(std::remainder(e.heading - w.heading, 2 * kPi)) > 0.3) wrong += 0.05;
        });
        longest = std::max(longest, wrong);
    }
    std::printf("tipped over 200 times: wrong for %.1f s at most\n", longest);
    CHECK(longest < 6);
}

GpsFix fixAt(double t, float speed) {
    GpsFix g;
    g.t = t; g.lat = 50; g.lon = 8; g.accuracy = 4; g.speed_accuracy = 0.4f; g.speed = speed;
    g.has_speed = true;
    return g;
}

void wildFixes() {
    Setup s;
    s.start_speed = 20;
    Drive d(s);
    d.turn = [](double) { return 0.02; };
    MotionFilter f;
    d.run(f, 60, [](const Truth&, const EgoMotion&) {});
    const EgoMotion before = f.at(d.now.t);
    GpsFix wild = fixAt(d.now.t, 55);
    wild.lat = 51;
    wild.has_altitude = true; wild.altitude = 3000;
    wild.has_heading = true; wild.heading = 1;
    f.pushGps(wild);
    const EgoMotion after = f.at(d.now.t);
    NEAR(after.speed, before.speed, 0.3);
    NEAR(after.lat, before.lat, 0.001);
    NEAR(after.altitude, before.altitude, 20);
    // Three in a row that agree are right, the filter was wrong.
    d.gps_on = [](double) { return false; };
    for (int i = 1; i <= 6; ++i) {
        d.run(f, 60 + i, [](const Truth&, const EgoMotion&) {});
        f.pushGps(fixAt(d.now.t, 40));
    }
    CHECK(f.at(d.now.t).speed > 30);
}

void pauses() {
    Setup s;
    s.start_speed = 20;
    Drive d(s);
    country(d);
    d.imu_on = d.gps_on = [](double t) { return t < 60 || t > 660; };   // Ten minutes in the background
    MotionFilter f;
    Spread later;
    bool doubt = true, honest = true;
    d.run(f, 760, [&](const Truth& w, const EgoMotion& e) {
        if (w.t > 75 && w.t < 659) doubt = doubt && std::isinf(e.speed_sigma) && !e.gps_ok;
        if (w.t > 660 && w.t < 670) honest = honest && (std::isinf(e.speed_sigma) || std::fabs(e.speed - w.speed) < 3.5 * e.speed_sigma);
        if (w.t > 665) later.add(e.speed - w.speed);
    });
    std::printf("after a pause: speed %.2f / %.2f m/s\n", later.at(50), later.at(95));
    CHECK(doubt);
    CHECK(honest);
    CHECK(later.at(95) < 1.0);

    // The clock starts again at zero.
    Drive again(s);
    country(again);
    Spread restarted;
    again.run(f, 60, [&](const Truth& w, const EgoMotion& e) { if (w.t > 10) restarted.add(e.speed - w.speed); });
    CHECK(restarted.at(95) < 1.0);

    // reset() forgets everything.
    f.reset();
    CHECK(std::isinf(f.at(60).speed_sigma));
}

/// The driver turns the phone while driving, or it slips while the sensors sleep.
void phoneMoved(double pitch, double roll, double yaw, bool seen) {
    Setup s;
    s.start_speed = 20;
    Drive d(s);
    country(d);
    MotionFilter f;
    d.run(f, 60, [](const Truth&, const EgoMotion&) {});
    Spread speed, slope;
    double trusted = 0;
    if (!seen) d.imu_on = [](double t) { return t > 60.2; };
    for (int i = 1; i <= 35; ++i) {                      // Takes 0.7 s
        const double k = seen ? i / 35.0 : 1;
        d.s.pitch = 0.05 + k * (pitch - 0.05);
        d.s.roll = k * roll;
        d.s.yaw = k * yaw;
        d.run(f, 60 + 0.02 * i, [](const Truth&, const EgoMotion&) {});
    }
    double wrong_time = 0;
    d.run(f, 260, [&](const Truth& w, const EgoMotion& e) {
        if (std::isfinite(e.speed_sigma) && std::fabs(e.speed - w.speed) > 3 * e.speed_sigma + 0.5) wrong_time += 0.05;
        if (e.slope_valid && std::fabs(e.slope - w.slope) > 0.05) trusted += 0.05;
        if (w.t < 75) return;
        speed.add(e.speed - w.speed);
        if (e.slope_valid && w.t > 120) slope.add(100 * (e.slope - w.slope));
    });
    float p = 0, r = 0;
    CHECK(f.mountAngles(p, r));
    std::printf("phone %s to %.0f %.0f %.0f deg: speed %.2f / %.2f m/s, wrong for %.1f s, gradient %.2f %%, wrong for %.1f s, mount %.1f %.1f deg\n",
                seen ? "turned" : "slipped", pitch * 57.3, roll * 57.3, yaw * 57.3, speed.at(50), speed.at(95), wrong_time, slope.at(50), trusted, p * 57.3, r * 57.3);
    NEAR(p, pitch, rad(2));
    NEAR(r, roll, rad(2.5));
    CHECK(wrong_time < 4);
    CHECK(trusted < 4);
    CHECK(speed.at(95) < 1.0);
    CHECK(slope.at(50) < 1.2);
}

/// The usual moment for that: a red light. A standing car must keep reading zero.
void phoneTurnedAtLight(double pitch, double roll, double yaw) {
    Setup s;
    s.start_speed = 15;
    Drive d(s);
    d.accel = [](double t) { return t < 40 ? 0.0 : t < 50 ? -2.0 : t < 70 ? 0.0 : t < 80 ? 1.5 : 0.0; };
    MotionFilter f;
    double top = 0, error = 0;
    int bad = 0;
    auto look = [&](const Truth& w, const EgoMotion& e) {
        if (w.t > 50 && w.t < 70) { top = std::max(top, double(e.speed)); bad += !std::isfinite(e.speed_sigma); }
        if (w.t > 71) error = std::max(error, std::fabs(e.speed - w.speed));
    };
    d.run(f, 58, look);
    for (int i = 1; i <= 50; ++i) {
        const double k = 0.5 - 0.5 * std::cos(kPi * i / 50);
        d.s.pitch = 0.05 + k * pitch;
        d.s.roll = k * roll;
        d.s.yaw = k * yaw;
        d.run(f, 58 + 0.02 * i, look);
    }
    d.run(f, 110, look);
    std::printf("phone turned by %.0f %.0f %.0f deg at a light: speed up to %.2f m/s while standing, error up to %.2f after\n",
                pitch * 57.3, roll * 57.3, yaw * 57.3, top, error);
    CHECK(top < 0.5);
    CHECK(bad == 0);
    CHECK(error < 1.5);
}

void gpsOnly() {
    MotionFilter f;
    for (int t = 0; t < 30; ++t) f.pushGps(fixAt(t, 25));
    NEAR(f.at(29.2).speed, 25, 0.3);
    CHECK(f.at(29.2).speed_sigma < 1.5f && f.at(29.2).gps_ok && !f.at(29.2).slope_valid);
    CHECK(f.at(40).speed_sigma > 5 && !f.at(40).gps_ok);

    // Three inertial samples and then silence must not block GPS.
    f.reset();
    for (int i = 0; i < 3; ++i) f.pushImu(0.01 * i, {0, 0, -9.8f}, {});
    for (int t = 1; t < 10; ++t) f.pushGps(fixAt(t, 25));
    NEAR(f.at(9).speed, 25, 0.3);
}

void reversing() {
    Setup s;
    Drive d(s);
    // The simulated car only drives forward: turn the phone's world by 180 degrees instead.
    d.accel = [](double t) { return t < 20 ? 0 : t < 23 ? 1.0 : t < 30 ? 0 : -1.0; };
    d.s.yaw = kPi;
    MotionFilter f;
    double top = 0, error = 0;
    bool stood = false;
    d.run(f, 45, [&](const Truth& w, const EgoMotion& e) {
        top = std::max(top, double(e.speed));
        if (w.t > 24) error = std::max(error, std::fabs(e.speed - w.speed));
        if (w.t > 35) stood = e.speed == 0;
    });
    std::printf("reversing: up to %.1f m/s, error up to %.2f\n", top, error);
    NEAR(top, 3, 1);
    CHECK(error < 1.2);
    CHECK(stood);
}

void nonsense() {
    Setup s;
    s.start_speed = 20;
    s.barometer = true;
    Drive d(s);
    country(d);
    MotionFilter f;
    const float nan = std::numeric_limits<float>::quiet_NaN();
    int bad = 0;
    Spread speed;
    d.run(f, 120, [&](const Truth& w, const EgoMotion& e) {
        bad += !sane(e);
        const double t = w.t + 0.001;
        f.pushImu(t, {nan, 0, 0}, {});
        f.pushImu(t, {0, 0, kInf}, {0, -kInf, 0});
        f.pushImu(nan, {0, 0, -9.8f}, {});
        f.pushImu(t, {1e9f, 0, 0}, {});
        f.pushPressure(t, nan);
        f.pushPressure(t, 0);
        f.pushPressure(t, -kInf);
        f.pushPressure(nan, 1000);
        GpsFix g = fixAt(t, nan);
        g.has_heading = g.has_altitude = true;
        g.heading = nan; g.altitude = kInf; g.accuracy = nan; g.speed_accuracy = nan;
        g.lat = nan;
        f.pushGps(g);
        g = fixAt(w.t, 1e6f);
        g.lon = 1000;
        f.pushGps(g);
        g.t = nan;
        f.pushGps(g);
        bad += !std::isinf(f.at(nan).speed_sigma);
        if (w.t > 15) speed.add(e.speed - w.speed);
    });
    CHECK(bad == 0);
    CHECK(speed.at(95) < 0.7);

    // Any value a sensor can deliver, in any order.
    std::mt19937 dice(5);
    std::uniform_real_distribution<float> any(-1, 1);
    f.reset();
    double t = 100;
    for (int i = 0; i < 200000; ++i) {
        t += 0.02 * (any(dice) + 0.7);
        f.pushImu(t, {60 * any(dice), 60 * any(dice), 60 * any(dice)}, {30 * any(dice), 30 * any(dice), 30 * any(dice)});
        if (i % 10 == 0) f.pushPressure(t, 700 + 390 * any(dice));
        if (i % 100 == 0) {
            GpsFix g = fixAt(t + any(dice), 50 + 50 * any(dice));
            g.lat = 90 * any(dice); g.lon = 180 * any(dice);
            g.has_heading = g.has_altitude = true;
            g.heading = 6 * any(dice); g.altitude = 9000 * any(dice);
            f.pushGps(g);
        }
        if (i % 7 == 0) bad += !sane(f.at(t + any(dice)));
    }
    CHECK(bad == 0);
}

void longDrive() {
    Setup s;
    s.start_speed = 20;
    s.barometer = true;
    Drive d(s);
    country(d);
    d.gps_on = [](double t) { return std::fmod(t, 700) > 90; };
    MotionFilter f;
    Spread speed;
    int bad = 0;
    d.run(f, 3000, [&](const Truth&, const EgoMotion&) {});
    g_requests = 0;
    d.run(f, 9000, [&](const Truth& w, const EgoMotion& e) {
        bad += !sane(e);
        if (w.t > 8900) { const long own = g_requests; speed.add(e.speed - w.speed); g_requests = own; }
    });
    CHECK(g_requests == 0);
    CHECK(bad == 0);
    CHECK(speed.at(95) < 0.6);

    using clock = std::chrono::steady_clock;
    const auto start = clock::now();
    constexpr int n = 200000;
    for (int i = 1; i <= n; ++i) f.pushImu(d.now.t + 0.005 * i, {0.1f, 0, -9.8f}, {});
    const double us = std::chrono::duration<double, std::micro>(clock::now() - start).count() / n;
    std::printf("two and a half hours: speed %.2f m/s, %.2f us per inertial sample\n", speed.at(95), us);
    CHECK(us < 20);
}

} // namespace

int main() {
    nothingKnown();
    speedAndGradient(0.05, 0, 0, false, 100, 0.15);
    speedAndGradient(0.05, 0, 0, true, 100, 0.15);
    speedAndGradient(rad(30), rad(20), rad(15), true, 200, 0.4);
    speedAndGradient(rad(-30), rad(-20), rad(-15), false, 50, 0.0);
    speedAndGradient(rad(15), rad(-10), rad(8), true, 400, 0.1);
    barometerAlone(0.4);
    barometerAlone(3);
    stopAndGo(0.1);
    stopAndGo(0.5);
    longTunnel();
    tunnel(false, 10, 1.0);
    tunnel(false, 30, 3.0);
    tunnel(true, 30, 2.0);
    tunnel(true, 60, 2.5);
    trafficLights(0, true);
    trafficLights(0.25, true);
    trafficLights(0, false);
    bodyPitch();
    badTimes();
    kerbs(0.05);
    kerbs(0.45);
    phoneFalls();
    wildFixes();
    pauses();
    phoneMoved(-0.35, 0.3, -0.2, true);
    phoneMoved(-0.35, 0.3, -0.2, false);
    phoneMoved(0.15, 0, 0.05, true);
    phoneMoved(0.15, 0, 0.05, false);
    phoneMoved(0.05, 0.2, 0, true);
    phoneMoved(0.05, 0, 0.25, true);
    phoneTurnedAtLight(-0.3, 0, 0);
    phoneTurnedAtLight(0.12, 0.1, 0);
    phoneTurnedAtLight(0, 0.3, 0.2);
    phoneTurnedAtLight(0, 0, -0.25);
    gpsOnly();
    reversing();
    nonsense();
    longDrive();
    return REPORT();
}
