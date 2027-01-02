/// Tilt meter with made-up drives: the truth is known exactly.
#include "check.hpp"
#include "miles/offroad.hpp"
#include "offroad/car.hpp"

using namespace miles;
using car::Car;
using car::kDegree;
using car::Spread;

namespace {

/// Lets the car run for `seconds`; `drive` gives speed and turning, `look` is called 20 times per second.
template <class Drive, class Look>
void run(Car& c, TiltMeter& m, double seconds, bool gps, Drive drive, Look look) {
    const int steps = static_cast<int>(seconds / Car::kStep);
    for (int i = 0; i < steps; ++i) {
        double v = 0, w = 0;
        drive(c.t, v, w);
        c.step(v, w);
        m.gyro(c.t, c.rate());
        m.accel(c.t + 0.002, c.force());
        if (i % 200 == 0) { const GpsFix f = c.fix(); if (gps) m.gps(f); }
        if (i % 10 == 0) look();
    }
}
const auto kStand = [](double, double& v, double& w) { v = w = 0; };
const auto kTrail = [](double t, double& v, double& w) { v = 5 + 3 * std::sin(t / 7); w = 0.35 * std::sin(t / 5); };

void wild(bool gps, double side50, double side90) {
    Spread side, nose, sure;
    for (unsigned seed = 1; seed <= 5; ++seed) {
        Car c(seed);
        c.hills = 15 * kDegree;
        TiltMeter m;
        int n = 0;
        run(c, m, 120, gps, kTrail, [&] {
            if (++n < 200) return;
            const SlamPose p = m.held(c.t);
            const auto axes = bodyAxes(p);
            const double s = std::atan2(axes[1][2], axes[2][2]), up = std::asin(-axes[0][2]);
            side.add((s - c.side) / kDegree);
            nose.add((up - c.nose) / kDegree);
            sure.add(std::hypot(s - c.side, up - c.nose) / (1.5 * static_cast<double>(p.tilt_sigma)));
        });
    }
    std::printf("wild ground, GPS %s: sideways %.2f / %.2f, nose %.2f / %.2f deg (50 / 90 %%)\n", gps ? "on" : "off", side.at(.5), side.at(.9), nose.at(.5), nose.at(.9));
    CHECK(side.at(.5) < side50 && side.at(.9) < side90);
    CHECK(nose.at(.5) < side50 && nose.at(.9) < side90);
    CHECK(sure.at(.9) < 2);                         // the sigma is honest
}

} // namespace

int main() {
    {   // Nothing known before the first sample, never a made-up number.
        TiltMeter m;
        CHECK(!(m.at(5).sigma < 0.1f));
        CHECK(!(m.held(5).heading_sigma < 1e9f));
        CHECK(!m.zeroNow(5));
        m.accel(1, {NAN, 0, 0});
        m.gyro(1, {0, INFINITY, 0});
        CHECK(!(m.at(1).sigma < 0.1f));
    }
    {   // Signs: right wheels lower = +, nose up = +.
        for (const double s : {-20.0, 20.0}) for (const double n : {-25.0, 25.0}) {
            Car c;
            c.fixed_side = s * kDegree; c.fixed_nose = n * kDegree;
            TiltMeter m;
            run(c, m, 3, false, kStand, [] {});
            const Tilt t = m.at(c.t);
            NEAR(t.side / kDegree, s, 0.5);
            NEAR(t.nose / kDegree, n, 0.5);
            CHECK(t.sigma < 0.1f && !t.zeroed && m.standing());
        }
    }
    wild(true, 1.0, 2.5);
    wild(false, 3.0, 5.0);                          // bends of up to 0.3 g look like a slope when nobody tells the speed
    {   // 30 degrees sideways for five minutes: no limit, and it is not taken for a turned phone.
        for (const bool drives : {false, true}) {
            Car c;
            c.fixed_side = 30 * kDegree;
            TiltMeter m;
            Spread off;
            int n = 0;
            run(c, m, 300, true, [&](double t, double& v, double& w) { if (drives) kTrail(t, v, w); }, [&] { if (++n > 200) off.add(m.at(c.t).side / kDegree - 30); });
            std::printf("30 degrees sideways for 5 minutes, %s: 50 / 99 %% off by %.2f / %.2f deg\n", drives ? "driving" : "standing", off.at(.5), off.at(.99));
            CHECK(off.at(.5) < 1.5 && off.at(.99) < 4);
        }
    }
    {   // A phone that leans 20 degrees back, 6 to the side and looks 15 degrees to the right.
        Car c;
        c.phone_nose = 20 * kDegree; c.phone_side = -6 * kDegree; c.phone_yaw = 15 * kDegree;
        TiltMeter m;
        TiltZero looks;
        looks.yaw = static_cast<float>(c.phone_yaw);
        m.setZero(looks);
        run(c, m, 3, true, kStand, [] {});
        NEAR(m.at(c.t).nose / kDegree, 17.8, 1);    // 20 along the view, seen from a car that points 15 degrees to the left of it
        CHECK(!m.at(c.t).zeroed);
        CHECK(m.zeroNow(c.t));
        CHECK(m.zero().set && m.at(c.t).zeroed);
        NEAR(m.at(c.t).side / kDegree, 0, 0.3);
        NEAR(m.at(c.t).nose / kDegree, 0, 0.3);
        NEAR(m.zero().yaw, c.phone_yaw, 1e-6);
        // The camera may find the direction later. Level stays level, and nonsense changes nothing.
        for (const float yaw : {0.0f, NAN, 2.0f, looks.yaw}) {
            m.setYaw(yaw);
            CHECK(m.zero().set && m.zero().side != 0 && (yaw == looks.yaw) == (m.zero().yaw != 0));
            NEAR(m.at(c.t).nose / kDegree, 0, 0.3);
        }
        // Zero while moving is refused and changes nothing.
        const TiltZero before = m.zero();
        int allowed = 0;
        c.hills = 15 * kDegree;
        Spread side, nose;
        int n = 0;
        run(c, m, 60, true, kTrail, [&] {
            if (++n < 40) return;
            allowed += m.zeroNow(c.t);
            const Tilt t = m.at(c.t);
            side.add((t.side - c.side) / kDegree);
            nose.add((t.nose - c.nose) / kDegree);
        });
        CHECK(allowed == 0);
        CHECK(m.zero().side == before.side && m.zero().nose == before.nose);
        std::printf("inclined phone after zero, as shown: sideways %.2f / %.2f, nose %.2f / %.2f deg (50 / 90 %%)\n", side.at(.5), side.at(.9), nose.at(.5), nose.at(.9));
        CHECK(side.at(.5) < 1.5 && nose.at(.5) < 1.5 && side.at(.9) < 3.5 && nose.at(.9) < 3.5);
        // The stored zero brings the same picture in the next drive.
        TiltMeter again;
        again.setZero(before);
        c.hills = 0;
        run(c, again, 8, true, kStand, [] {});
        NEAR(again.at(c.t).side / kDegree, 0, 0.5);
        NEAR(again.at(c.t).nose / kDegree, 0, 0.5);
    }
    {   // The direction: turning on a side slope, offset learned while standing, then kept over minutes.
        Car c;
        c.fixed_side = 12 * kDegree;
        c.heading = 0;
        TiltMeter m;
        run(c, m, 4, true, kStand, [] {});
        NEAR(m.offset().z, c.errors.gyro_offset.z, 3e-4);
        const double h0 = levelHeading(m.held(c.t)) - c.heading;
        run(c, m, 60, true, kTrail, [] {});
        const double off1 = car::wrap(levelHeading(m.held(c.t)) - c.heading - h0) / kDegree;
        run(c, m, 10, true, kStand, [] {});
        run(c, m, 240, true, kTrail, [] {});
        const double off2 = car::wrap(levelHeading(m.held(c.t)) - c.heading - h0) / kDegree;
        std::printf("direction by the gyroscope: %.2f deg off after 1 minute, %.2f after 5\n", off1, off2);
        NEAR(off1, 0, 2.5);
        NEAR(off2, 0, 10);
        CHECK(m.held(c.t).heading_sigma < 0.3f);
    }
    std::printf("-- switched on while the car brakes, or in a bend: the first look is wrong, and the dial stays empty until it is right\n");
    for (const int what : {0, 1, 2}) for (const bool gps : {true, false}) {
        Car c(3);
        TiltMeter none, m;
        const double v0 = what == 0 ? 14 : 10;
        run(c, none, 8, true, [&](double, double& v, double&) { v = v0; }, [] {});
        if (what == 1) run(c, none, 2, true, [&](double, double& v, double& w) { v = v0; w = 0.4; }, [] {});
        const double t0 = c.t;
        double most = 0, empty = 0;
        run(c, m, 12, gps, [&](double t, double& v, double& w) { v = what == 0 ? 3 : v0; w = what == 1 && t < t0 + 3 ? 0.4 : 0; }, [&] {
            const Tilt t = m.at(c.t);
            if (!(t.sigma < 0.1f)) { empty = c.t - t0; return; }
            most = std::max(most, static_cast<double>(std::max(std::fabs(t.side), std::fabs(t.nose))) / kDegree);
        });
        std::printf("%-16s GPS %s: empty for %.1f s, then off by %.1f deg at most\n", what == 0 ? "braking" : what == 1 ? "bend" : "straight on", gps ? "on " : "off", empty, most);
        CHECK(most < 8 && empty > 0.5 && empty < (gps ? 4 : 10.5));
    }
    std::printf("-- backwards in a bend: the car leans the other way\n");
    for (const double v : {-1.5, -2.5, 2.5}) {
        Car c(4);
        TiltMeter m;
        run(c, m, 3, true, kStand, [] {});
        CHECK(m.rolling() == 0);
        int n = 0, right = 0, looks = 0;
        Spread side;
        run(c, m, 14, true, [&](double, double& speed, double& w) { speed = v; w = v / 6; }, [&] {
            if (++n < 50) return;
            side.add(static_cast<double>(m.at(c.t).side) / kDegree);
            ++looks;
            right += m.rolling() == (v > 0 ? 1 : -1);
        });
        std::printf("%.1f m/s, radius 6 m: off by %.1f deg at most, knows the way it rolls %d of %d\n", v, side.at(1), right, looks);
        CHECK(side.at(1) < 1.5 && right > 0.95 * looks);
        run(c, m, 3, true, kStand, [] {});
        CHECK(m.rolling() == 0);                    // it may roll off either way now
        run(c, m, 5, true, [&](double, double& speed, double&) { speed = -v; }, [] {});
        CHECK(m.rolling() == (v > 0 ? -1 : 1));
    }
    {   // No gyroscope: still a tilt, but no direction. A hole in the samples. The clock set back. A reset.
        Car c;
        c.fixed_nose = 10 * kDegree;
        TiltMeter m;
        for (int i = 0; i < 1000; ++i) { c.step(0, 0); m.accel(c.t, c.force()); }
        NEAR(m.at(c.t).nose / kDegree, 10, 1);
        CHECK(!(m.held(c.t).heading_sigma < 1e9f));
        CHECK(!(m.at(c.t + 2).sigma < 0.1f));                   // the sensor is silent
        c.t += 30;
        c.fixed_nose = -10 * kDegree;
        run(c, m, 1, true, kStand, [] {});
        NEAR(m.at(c.t).nose / kDegree, -10, 1);
        c.t -= 1000;
        run(c, m, 4, true, kStand, [] {});
        NEAR(m.at(c.t).nose / kDegree, -10, 1);
        CHECK(m.zeroNow(c.t));
        const uint32_t piece = m.held(c.t).piece;
        m.reset();
        CHECK(!m.zero().set && m.held(c.t).piece == piece + 1);
        CHECK(!(m.at(c.t).sigma < 0.1f));
    }
    {   // SLAM takes over without a jump, and what was before comes back without one when it is gone.
        Car c;
        TiltMeter m;
        run(c, m, 20, false, kStand, [] {});
        float last = m.at(c.t).side, most = 0;
        for (int i = 0; i < 4000; ++i) {
            c.step(5, 0);
            m.gyro(c.t, c.rate());
            m.accel(c.t, c.force());
            if (i < 2000 && i % 10 == 0) {
                SlamPose p;
                p.t = c.t - 0.06;
                p.state = SlamState::TRACKING;
                p.turn = car::quaternion(1.3, 0, 3 * kDegree);              // it says: three degrees to the right
                p.tilt_sigma = 0.01f;
                m.slam(p);
            }
            const float now = m.at(c.t).side;
            most = std::max(most, std::fabs(now - last));
            last = now;
            if (i == 1999) NEAR(now / kDegree, 3, 0.5);
        }
        CHECK(most < 0.2f * static_cast<float>(kDegree));
        CHECK(std::fabs(last) < 2 * kDegree);
    }
    return REPORT();
}
