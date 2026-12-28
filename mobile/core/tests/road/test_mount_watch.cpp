/// Does the filter feel at once that the phone was turned in its holder, and
/// does it keep quiet about everything else that shakes a car?

#include "check.hpp"
#include "road/test_motion_sim.hpp"
#include <string>

using namespace miles;
using sim::Drive;
using sim::Setup;
using sim::Truth;
using sim::kPi;
using sim::rad;

namespace {

using Make = std::function<void(Drive&)>;
/// Changes the mount for the moment `t`; what it adds is taken away again before the next call.
using Mount = std::function<void(Setup&, double t)>;

struct Report { MountTurn turn; double seen_at; };

std::vector<Report> drive(Setup setup, double end, const Make& make, const Mount& mount, MotionFilter& f,
                          const std::function<void(const Truth&, const EgoMotion&)>& also = nullptr) {
    std::vector<Report> out;
    Drive d(setup);
    if (make) make(d);
    uint32_t last = 0;
    while (d.now.t < end) {
        const double t = d.now.t;
        d.s.pitch = setup.pitch; d.s.yaw = setup.yaw; d.s.roll = setup.roll;
        if (mount) mount(d.s, t);
        d.run(f, t + 0.5 / setup.rate, [&](const Truth& w, const EgoMotion& e) {
            MountTurn m;
            while (f.mountTurn(last, m)) { CHECK(m.serial == last + 1); last = m.serial; out.push_back({m, w.t}); }
            if (also) also(w, e);
        });
    }
    return out;
}

/// From 0 to 1 within `takes` seconds.
double step(double t, double at, double takes) { return 0.5 - 0.5 * std::cos(kPi * std::clamp((t - at) / takes, 0.0, 1.0)); }
double pulse(double t, double at, double takes) { return t > at && t < at + takes ? std::sin(kPi * (t - at) / takes) : 0; }

/// Nothing here is a turn of the phone. Doubtful ones are allowed now and then, the camera decides about them.
void quiet(const std::string& name, const Setup& setup, double end, const Make& make, const Mount& mount = nullptr, int doubtful = 0) {
    int maybe = 0, wrong = 0;
    for (unsigned seed = 1; seed <= 8; ++seed) {
        Setup s = setup;
        s.seed = seed;
        MotionFilter f;
        for (const Report& r : drive(s, end, make, mount, f)) (r.turn.kind == MountTurn::Kind::MAYBE ? maybe : wrong)++;
    }
    std::printf("%-32s false %d, doubtful %d in %.0f min\n", name.c_str(), wrong, maybe, 8 * end / 60);
    CHECK(wrong == 0);
    CHECK(maybe <= doubtful);
}

Setup at(double speed) {
    Setup s;
    s.start_speed = speed;
    return s;
}

void carsShake() {
    // Holes and kerbs: a short hard blow, then the springs bring the body back. Cheap sensors end at 2 g.
    for (const double speed : {8.0, 14.0, 30.0}) for (const double range : {78.0, 19.6}) {
        Setup s = at(speed);
        s.range = range;
        quiet("holes, " + std::to_string(static_cast<int>(speed)) + " m/s", s, 120, [](Drive& d) {
            d.blow = [](double t) {
                double sum = 0;
                for (int i = 0; i < 9; ++i) {
                    const double way = i % 2 ? 60 : -60, begin = 30 + 10 * i, takes = 0.02 + 0.005 * i;
                    sum += way * (pulse(t, begin, takes) - takes / 0.12 * pulse(t, begin + takes, 0.12));
                }
                return sum;
            };
        }, nullptr, 2);
    }
    // A speed bump of 10 cm every ten seconds lifts first the front axle, then the other one.
    for (const double speed : {3.0, 5.0, 8.0}) {
        const auto height = [speed](double t, double ahead) {
            const double x = std::fmod(speed * t, 10 * speed) - 5 * speed + ahead;
            return t > 25 && x > 0 && x < 4 ? 0.05 * (1 - std::cos(2 * kPi * x / 4)) : 0;
        };
        const auto body = [height](double t) { return 0.6 * height(t, 2.7) + 0.4 * height(t, 0); };
        quiet("speed bumps, " + std::to_string(static_cast<int>(speed)) + " m/s", at(speed), 120, [body](Drive& d) {
            d.blow = [body](double t) { return (body(t + 0.01) - 2 * body(t) + body(t - 0.01)) / 1e-4; };
        }, [height](Setup& s, double t) { s.pitch -= (height(t, 2.7) - height(t, 0)) / 2.7; }, 1);
    }
    quiet("gravel", at(15), 180, [](Drive& d) {
        d.blow = [](double t) {
            double sum = 0;
            for (int i = 0; i < 12; ++i) sum += 1.5 * std::sin(2 * kPi * (1.3 + 2.37 * i) * t + i * i);
            return sum;
        };
    }, [](Setup& s, double t) {
        for (int i = 0; i < 6; ++i) {
            s.pitch += rad(0.15) * std::sin(2 * kPi * (0.9 + 1.7 * i) * t + i);
            s.roll += rad(0.2) * std::sin(2 * kPi * (0.8 + 1.3 * i) * t + 2 * i);
        }
    }, 1);
    quiet("hard braking", at(30), 100, [](Drive& d) { d.accel = [](double t) { return t > 60 && t < 63 ? -9.0 : 0.0; }; }, nullptr, 1);
    quiet("stop and go", at(12), 200, [](Drive& d) {
        d.accel = [](double t) { const double x = std::fmod(t, 40); return x < 20 ? 0 : x < 24 ? -3 : x < 30 ? 0 : x < 34 ? 3 : 0.0; };
    }, nullptr, 1);
}

void carsTurn() {
    // The phone sits in front of the rear axle, so in a bend it moves sideways a little.
    for (const double ahead : {0.8, 1.5}) {
        const auto bend = [ahead](double speed, const std::function<double(double)>& turn) {
            return [=](Setup& s, double t) { s.yaw -= std::atan(ahead * turn(t) / speed); };
        };
        const auto roundabout = [](double t) {
            const double x = std::fmod(t, 25);
            return x > 10 && x < 20 ? 0.6 * std::min({1.0, x - 10, 20 - x}) : 0;
        };
        quiet("roundabouts", at(7), 180, [&](Drive& d) { d.turn = roundabout; }, bend(7, roundabout), 1);
        const auto winding = [](double t) { return 0.35 * std::sin(2 * kPi * t / 12); };
        quiet("tight bends", at(10), 180, [&](Drive& d) { d.turn = winding; }, bend(10, winding), 1);
        const auto spiral = [](double t) { return t > 30 ? 0.55 * std::min(1.0, (t - 30) / 2) : 0; };
        quiet("spiral of a car park", at(4), 180, [&](Drive& d) {
            d.turn = spiral;
            d.slope = [](double x) { return x > 130 && x < 500 ? 0.12 * std::min(1.0, (x - 130) / 2.7) : 0; };
        }, bend(4, spiral), 1);
    }
}

/// Round an obstacle at 100 km/h, braking: the tyres drift and the body leans. Just then nobody may take the position away.
void carsSwerve() {
    const auto turn = [](double t) { return t > 40 && t < 44 ? 0.24 * std::sin(kPi * (t - 40)) * (t < 42 ? 1 : 0.6) : 0; };
    for (const double drift : {1.0, 3.0})
        quiet("swerve, drifts " + std::to_string(static_cast<int>(drift)) + " degrees", at(28), 60, [turn](Drive& d) {
            d.turn = turn;
            d.accel = [](double t) { return t > 40 && t < 42 ? -4.0 : 0.0; };
        }, [turn, drift](Setup& s, double t) {
            s.yaw += rad(drift) * turn(t - 0.1) / 0.24;
            s.roll -= rad(4) * turn(t - 0.1) / 0.24;
        }, 8);                                          // once per swerve the camera may be asked
}

void carsStand() {
    const Make slam = [](Drive& d) {
        d.blow = [](double t) { return 15 * pulse(t, 40, 0.04) - 8 * pulse(t, 40.05, 0.075) + 15 * pulse(t, 55, 0.04) - 8 * pulse(t, 55.05, 0.075); };
    };
    quiet("doors slam", at(0), 90, slam);
    quiet("somebody gets in", at(0), 90, nullptr, [](Setup& s, double t) {
        s.roll += rad(0.8) * step(t, 40, 0.8) + (t > 40 ? rad(0.6) * std::exp((40 - t) / 0.4) * std::sin(9 * (t - 40)) : 0);
        s.pitch += rad(0.3) * step(t, 40, 0.8);
    });
    for (const double speed : {0.0, 20.0})
        quiet("the phone vibrates", at(speed), 90, nullptr, [](Setup& s, double t) {
            if (std::fmod(t, 10) < 5 || std::fmod(t, 10) > 6.5) return;
            s.pitch += 0.002 * std::sin(2 * kPi * 23 * t);
            s.yaw += 0.002 * std::sin(2 * kPi * 23 * t);
        }, speed > 0 ? 2 : 0);
    quiet("the engine starts", at(0), 60, nullptr, [](Setup& s, double t) {
        s.vibration = 8 * pulse(t, 30, 1.5);
        if (t > 30) s.roll += rad(1) * std::exp((30 - t) / 0.5) * std::sin(18 * (t - 30));
    });
    // Phones correct the offset of their gyroscope when they rest, and that is a sudden step.
    quiet("the offset changes", at(0), 90, nullptr, [](Setup& s, double t) {
        s.gyro_bias = t < 40 ? miles::Vec3{0.002f, -0.027f, -0.024f} : t < 60 ? miles::Vec3{} : miles::Vec3{0.02f, 0.01f, 0.02f};
    });
    // Out of a parking space with the wheel turned, too slow for the filter to notice that it moves.
    quiet("the car creeps", at(0), 90, nullptr, [](Setup& s, double t) { s.yaw += rad(3) * step(t, 40, 1); }, 8);
    // Touched, but it stays where it was.
    quiet("touched", at(20), 60, nullptr, [](Setup& s, double t) {
        const double k = t > 40 && t < 41 ? std::sin(2 * kPi * (t - 40)) : 0;
        s.pitch += rad(1) * k * std::sin(20 * t);
        s.yaw += rad(1) * k * std::sin(17 * t);
    }, 2);
}

/// Phones that measure seldom, or not all the time.
void weakSensors() {
    // Trembling that is faster than the sensor looks like slow turns.
    Setup s = at(20);
    s.rate = 50;
    s.gyro_noise = 0.02;
    quiet("trembling, 50 Hz", s, 180, nullptr, nullptr, 12);
    // Every seven seconds some samples are missing while the body swings on its springs.
    quiet("missing samples", at(25), 180, [](Drive& d) { d.imu_on = [](double t) { return std::fmod(t, 7) > 0.15; }; },
          [](Setup& m, double t) { m.pitch += rad(0.8) * std::sin(2 * kPi * 2.3 * t); }, 2);
}

/// The car creeps, then leaves its parking space with the wheel turned. That is no hand at the phone.
void pullingOut() {
    for (const double radius : {5.5, 8.0, 12.0}) {
        quiet("pulling out, radius " + std::to_string(static_cast<int>(radius)) + " m", at(0), 60, [radius](Drive& d) {
            d.accel = [](double t) { return t < 40 ? 0 : t < 41.5 ? 0.3 : t < 43.5 ? 1.5 : 0.0; };
            d.turn = [&d, radius](double t) { return t < 46 ? d.now.speed / radius : 0; };
        });
    }
}

void turnsAreFelt() {
    struct Case { double pitch, yaw, roll, takes, speed; bool certain; };
    for (const Case& c : {Case{1.3, 0, 0, 0.3, 25, true}, Case{-1.3, 0, 0, 1.0, 25, true}, Case{0, 1.5, 0, 0.3, 25, true}, Case{0, -2, 0, 0.8, 15, true},
                          Case{0, 0, 5, 0.4, 25, true},  Case{0, 0, -6, 0.8, 10, true}, Case{2, -2, 3, 0.5, 15, true},  Case{-2, 0, 0, 0.1, 12, true},
                          Case{2, 0, 0, 0.5, 0, true},   Case{2, -2, 3, 0.5, 0, true},  Case{0, 2, 0, 0.5, 0, false},   Case{1.5, 0, 0, 0.3, 9, false},
                          Case{8, 5, -6, 0.6, 20, true}, Case{-20, 0, 0, 0.8, 0, true}, Case{0, 20, 0, 0.8, 25, true},
                          Case{6, 0, 0, 0.5, 3, false}}) {
        const double size = std::max({std::fabs(c.pitch), std::fabs(c.yaw), std::fabs(c.roll)});
        int found = 0;
        double latest = 0, warned = 0, off = 0, most = 0;
        for (unsigned seed = 1; seed <= 6; ++seed) {
            Setup s = at(c.speed);
            s.seed = seed;
            MotionFilter f;
            const auto all = drive(s, 48, nullptr, [&](Setup& m, double t) {
                const double k = step(t, 40, c.takes);
                m.pitch += k * rad(c.pitch); m.yaw += k * rad(c.yaw); m.roll += k * rad(c.roll);
            }, f);
            bool now = false;
            for (const Report& r : all) {
                CHECK(r.seen_at > 40);
                if (r.turn.kind == MountTurn::Kind::HELD) { warned = std::max(warned, r.seen_at - 40); continue; }
                CHECK(r.turn.kind == MountTurn::Kind::TURNED || r.turn.kind == MountTurn::Kind::MAYBE);
                if (now || (c.certain && r.turn.kind != MountTurn::Kind::TURNED)) continue;
                now = true;
                latest = std::max(latest, r.seen_at - 40 - c.takes);
                const double miss[] = {r.turn.pitch - rad(c.pitch), r.turn.yaw - rad(c.yaw), r.turn.roll - rad(c.roll)};
                const double sigma[] = {r.turn.pitch_sigma, r.turn.yaw_sigma, r.turn.roll_sigma};
                for (int k = 0; k < 3; ++k) {
                    off = std::max(off, std::fabs(miss[k]) / rad(1));
                    most = std::max(most, std::fabs(miss[k]) / sigma[k]);
                }
            }
            found += now;
        }
        std::printf("turned by %5.1f %5.1f %5.1f deg in %.1f s at %2.0f m/s: found %d of 6, after %.1f s at most, wrong by %.2f deg = %.1f sigma at most\n",
                    c.pitch, c.yaw, c.roll, c.takes, c.speed, found, latest, off, most);
        CHECK(found == 6);
        CHECK(latest < 2);
        CHECK(off < 0.7 + 0.12 * size);
        CHECK(most < 3.5);
        if (size > 7 && c.takes < 0.9) { CHECK(warned > 0); CHECK(warned < 1); }
    }
}

void takenOut() {
    MotionFilter f;
    const auto all = drive(at(20), 60, nullptr, [](Setup& s, double t) { s.roll += rad(90) * step(t, 40, 1.0); }, f);
    CHECK(all.size() >= 2 && all.front().turn.kind == MountTurn::Kind::HELD && all.front().seen_at < 41);
    CHECK(!all.empty() && all.back().turn.kind == MountTurn::Kind::LOST && all.back().seen_at < 45);

    // The sensors fall silent while the phone is moved.
    MotionFilter g;
    const auto silent = drive(at(20), 60, [](Drive& d) { d.imu_on = [](double t) { return t < 40.5 || t > 50; }; },
                              [](Setup& s, double t) { s.pitch += rad(15) * step(t, 40, 0.8); }, g);
    CHECK(silent.size() >= 2 && silent[0].turn.kind == MountTurn::Kind::HELD && silent[1].turn.kind == MountTurn::Kind::LOST);
}

/// The filter itself must not take the turn for a hill, a dive of the nose or an acceleration.
void filterFollows() {
    for (const double pitch : {3.0, -3.0}) {
        MotionFilter f;
        double dive = 0, speed = 0;
        drive(at(20), 80, nullptr, [&](Setup& s, double t) { s.pitch += rad(pitch) * step(t, 40, 0.4); s.yaw += rad(2) * step(t, 40, 0.4); }, f,
              [&](const Truth& w, const EgoMotion& e) {
                  if (w.t < 42) return;
                  dive = std::max(dive, std::fabs(e.pitch_offset - w.body));
                  speed = std::max(speed, std::fabs(e.speed - w.speed));
              });
        float p = 0, r = 0;
        CHECK(f.mountAngles(p, r));
        std::printf("after a turn by %+.0f deg: nose %.2f deg, speed %.2f m/s wrong at most, mount %.2f %.2f deg\n", pitch, dive / rad(1), speed, p / rad(1), r / rad(1));
        CHECK(dive < rad(0.5));
        CHECK(speed < 0.8);
        NEAR(p, 0.05 + rad(pitch), rad(1.2));
        NEAR(r, 0, rad(1.2));
    }
}

void oldOnesAreForgotten() {
    MotionFilter f;
    CHECK(f.mountTurns() == 0);
    MountTurn m;
    CHECK(!f.mountTurn(0, m));
    const auto all = drive(at(25), 170, nullptr, [](Setup& s, double t) { if (t > 20) s.pitch += rad(static_cast<int>(t / 10) % 2 ? 1.5 : -1.5); }, f);
    CHECK(all.size() >= 14);
    CHECK(f.mountTurns() == all.size());
    CHECK(f.mountTurn(0, m) && m.serial == f.mountTurns() && m.kind == MountTurn::Kind::LOST);   // Too many were missed
    CHECK(f.mountTurn(f.mountTurns() - 1, m) && m.kind != MountTurn::Kind::LOST);
    CHECK(!f.mountTurn(f.mountTurns(), m));
    f.reset();
    CHECK(f.mountTurns() == 0);
}

} // namespace

int main() {
    carsShake();
    carsTurn();
    carsSwerve();
    carsStand();
    weakSensors();
    pullingOut();
    turnsAreFelt();
    takenOut();
    filterFollows();
    oldOnesAreForgotten();
    return REPORT();
}
