#ifndef MILES_TESTS_OFFROAD_WAYS_HPP
#define MILES_TESTS_OFFROAD_WAYS_HPP

/// Made-up ways, a driver who follows them, and one who knows nothing but the arrow.

#include "offroad/car.hpp"
#include "miles/offroad.hpp"
#include "miles/way_back.hpp"
#include <functional>

namespace ways {

using namespace miles;
using namespace car;
using Line = std::vector<std::array<double, 2>>;    ///< North, east [m]

/// True places of a drive with the way from the beginning; what the guide says is compared with them.
struct Truth {
    std::vector<std::array<double, 3>> p;           ///< North, east, along
    void add(double n, double e) {
        if (!p.empty() && std::hypot(n - p.back()[0], e - p.back()[1]) < 0.5) return;
        p.push_back({n, e, p.empty() ? 0 : p.back()[2] + std::hypot(n - p.back()[0], e - p.back()[1])});
    }
    double length() const { return p.empty() ? 0 : p.back()[2]; }
    /// Index of the nearest place between two indices.
    size_t nearest(double n, double e, size_t from, size_t to, double& away) const {
        size_t best = from;
        away = 1e18;
        for (size_t i = from; i <= to && i < p.size(); ++i) { const double d = std::hypot(n - p[i][0], e - p[i][1]); if (d < away) { away = d; best = i; } }
        return best;
    }
    /// Distance to the way, positive = it lies to the right of somebody who drives back.
    double aside(double n, double e, size_t i) const {
        const size_t a = std::min(p.size() - 1, i + 4), b = i > 4 ? i - 4 : 0;
        const double dn = p[b][0] - p[a][0], de = p[b][1] - p[a][1], len = std::hypot(dn, de);
        return len > 0 ? (dn * (p[i][1] - e) - de * (p[i][0] - n)) / len : 0;
    }
    /// First place on the way back that is so far from here.
    std::array<double, 3> before(size_t i, double n, double e, double metres) const {
        while (i > 0 && std::hypot(p[i][0] - n, p[i][1] - e) < metres) --i;
        return p[i];
    }
};

/// Turning that leads to a place `ahead` metres along a line; false at its end.
class Follower {
public:
    explicit Follower(Line l) : line_(std::move(l)) {}
    bool steer(const Car& c, double ahead, double& yaw_rate) {
        while (at_ + 1 < line_.size() && std::hypot(line_[at_][0] - c.north, line_[at_][1] - c.east) < ahead) ++at_;
        if (at_ + 1 >= line_.size() && std::hypot(line_.back()[0] - c.north, line_.back()[1] - c.east) < 2) return false;
        const double to = wrap(std::atan2(line_[at_][1] - c.east, line_[at_][0] - c.north) - c.heading), far = std::hypot(line_[at_][0] - c.north, line_[at_][1] - c.east);
        yaw_rate = 2 * c.speed * std::sin(to) / std::max(far, 2.0);
        if (std::fabs(to) > 1.5) yaw_rate = to > 0 ? 0.8 : -0.8;
        return true;
    }
private:
    Line   line_;
    size_t at_ = 0;
};

/// Winding track of about this length that never comes near itself.
inline Line windingOnce(double length, unsigned seed, double bend);
inline Line winding(double length, unsigned seed, double bend = 0.03) {
    for (unsigned again = 0;; ++again) {
        const Line l = windingOnce(length, seed + 1000 * again, bend);
        bool free = true;
        for (size_t i = 0; free && i < l.size(); i += 4) for (size_t j = i + 30; free && j < l.size(); j += 2) free = std::hypot(l[i][0] - l[j][0], l[i][1] - l[j][1]) > 35;
        if (free) return l;
    }
}
inline Line windingOnce(double length, unsigned seed, double bend) {
    std::mt19937 r(seed);
    std::normal_distribution<double> g;
    Line l{{0, 0}};
    double h = 0.4, k = 0;
    for (double s = 0; s < length; s += 2) {
        k = 0.96 * k + 0.28 * bend * g(r);
        h += 2 * std::clamp(k, -0.12, 0.12);
        l.push_back({l.back()[0] + 2 * std::cos(h), l.back()[1] + 2 * std::sin(h)});
    }
    return l;
}
/// Straight legs from corner to corner.
inline Line corners(const Line& c) {
    Line l;
    for (size_t i = 0; i + 1 < c.size(); ++i) {
        const double d = std::hypot(c[i + 1][0] - c[i][0], c[i + 1][1] - c[i][1]);
        for (double s = 0; s < d; s += 2) l.push_back({c[i][0] + s / d * (c[i + 1][0] - c[i][0]), c[i][1] + s / d * (c[i + 1][1] - c[i][1])});
    }
    l.push_back(c.back());
    return l;
}

/// Car with tilt meter and way memory, without SLAM: what the first version of the app has.
struct Rig {
    Car       car;
    TiltMeter tilt;
    WayMemory way;
    Truth     out;                                  ///< True places while recording
    bool      recording = true;
    bool      feels = true;                         ///< The tilt meter tells whether the car rolls forwards or backwards
    long      steps = 0;
    std::function<SlamPose(const Car&)> slam;       ///< Instead of "off"
    std::function<void()> look;                     ///< Ten times per second

    explicit Rig(unsigned seed) : car(seed) {}
    SlamPose pose() {
        if (slam) { const SlamPose p = slam(car); if (p.state != SlamState::OFF && p.state != SlamState::LOST) return p; }
        SlamPose p = tilt.held(car.t);
        if (slam) p.state = SlamState::LOST;
        return p;
    }
    void step(double v, double w) {
        car.step(v, w);
        tilt.gyro(car.t, car.rate());
        tilt.accel(car.t, car.force());
        if (recording) out.add(car.north, car.east);
        if (feels) way.setRolling(tilt.rolling());
        if (steps % 200 == 0) {
            const GpsFix f = car.fix();
            if (car.gps_on) { tilt.gps(f); way.gps(f, pose()); }
        }
        if (steps % 20 == 10) { way.add(pose()); if (look) look(); }
        ++steps;
    }
    void stand(double seconds) { for (int i = 0; i < seconds / Car::kStep; ++i) step(0, 0); }
    void follow(const Line& l, double v) {
        Follower f(l);
        double w = 0;
        while (f.steer(car, 3 + 0.5 * v, w)) step(v, w);
    }
    /// Turns round as a car does on a narrow track: to the side, back, and away.
    void turnRound() {
        const double want = wrap(car.heading + kPi);
        for (int k = 0; k < 12 && std::fabs(wrap(want - car.heading)) > 0.15; ++k) {
            const double side = wrap(want - car.heading) > 0 ? 1 : -1;
            for (int i = 0; i < 500 && std::fabs(wrap(want - car.heading)) > 0.1; ++i) step(1.5, side * 0.35);
            for (int i = 0; i < 60; ++i) step(0, 0);
            for (int i = 0; i < 400 && std::fabs(wrap(want - car.heading)) > 0.1; ++i) step(-1.2, side * 0.3);
            for (int i = 0; i < 60; ++i) step(0, 0);
        }
    }
};

/// SLAM without GPS as it was measured: 2 % wrong in size, its direction drifts by 1 degree in 100 s. Level axes begin at the first call.
struct Drifting {
    double size = 1.02, drift = 1 * kDegree / 100;
    SlamState state = SlamState::TRACKING;
    uint32_t piece = 0;
    SlamPose operator()(const Car& c) {
        if (!begun_) { begun_ = true; t0_ = c.t; h0_ = c.heading; n_ = c.north; e_ = c.east; way_ = c.way; }
        const double bend = drift * (c.t - t0_), dn = c.north - n_, de = c.east - e_, h = -h0_ + bend;      // small steps, each turned by the drift of its time
        x_ += size * (std::cos(h) * dn - std::sin(h) * de);
        y_ += size * (std::sin(h) * dn + std::cos(h) * de);
        way_slam_ += size * (c.way - way_);
        n_ = c.north; e_ = c.east; way_ = c.way;
        SlamPose p;
        p.t = c.t;
        p.state = state;
        p.piece = piece;
        p.place = {x_, y_, 0};
        p.turn = quaternion(wrap(c.heading - h0_ + bend + c.phone_yaw), c.nose, c.side);
        p.speed = {static_cast<float>(c.speed * std::cos(c.phone_yaw)), static_cast<float>(-c.speed * std::sin(c.phone_yaw)), 0};
        p.way = way_slam_;
        p.heading_sigma = static_cast<float>(std::max(0.5, 0.04 * (c.t - t0_)) * kDegree);
        p.place_sigma = static_cast<float>(0.3 + 0.03 * way_slam_);
        p.tilt_sigma = 0.01f; p.speed_sigma = 0.1f; p.size_sigma = 0.05f;
        p.standing = c.speed == 0;
        p.points = 60;
        return p;
    }
private:
    bool begun_ = false;
    double t0_ = 0, h0_ = 0, n_ = 0, e_ = 0, x_ = 0, y_ = 0, way_ = 0, way_slam_ = 0;
};

/// Drives back by the arrow alone and keeps the last direction while there is none; or, with `sees`, on its old tracks, as somebody who
/// sees them. The guide is the same for both.
struct ByArrow {
    bool   sees = false;
    Spread across, arrow, left, sure;
    int    shown = 0, unsure = 0, beside = 0, looks = 0;
    double ended = -1;                              ///< True distance to the start when it said ARRIVED
    size_t at = 0;                                  ///< True place on the recorded way

    /// True if the car arrived before `most` metres were driven.
    bool drive(Rig& r, double v, double most, const std::function<void(const WayGuide&)>& more = {}) {
        const Truth& way = r.out;
        r.recording = false;
        double away = 0, turn = 0, none = 0;
        at = way.nearest(r.car.north, r.car.east, 0, way.p.size() - 1, away);
        const double until = r.car.way + most;
        r.look = [&] {
            const WayGuide g = r.way.guide(r.pose());
            ++looks;
            if (more) more(g);
            at = way.nearest(r.car.north, r.car.east, at > 60 ? at - 60 : 0, std::min(way.p.size() - 1, at + 60), away);
            if (g.state == WayState::ARRIVED) { ended = std::hypot(r.car.north - way.p[0][0], r.car.east - way.p[0][1]); return; }
            unsure += g.state == WayState::UNSURE;
            beside += g.state == WayState::BESIDE;
            double& wheel = sees ? none : turn;
            if (g.state != WayState::ON_WAY && g.state != WayState::BESIDE) { wheel *= 0.9; return; }
            ++shown;
            if (g.state == WayState::ON_WAY) {
                const double ahead = std::clamp(2.5 * std::fabs(r.car.speed), 12.0, 30.0);
                const auto to = way.before(at, r.car.north, r.car.east, ahead);
                const double ideal = std::atan2(to[1] - r.car.east, to[0] - r.car.north) - r.car.heading;
                arrow.add(wrap(static_cast<double>(g.arrow) - ideal) / kDegree);
                across.add(static_cast<double>(g.aside) - way.aside(r.car.north, r.car.east, at));
                left.add(static_cast<double>(g.left) - way.p[at][2]);
                sure.add((static_cast<double>(g.aside) - way.aside(r.car.north, r.car.east, at)) / static_cast<double>(g.sigma));
            }
            wheel = std::clamp(1.2 * static_cast<double>(g.arrow), -0.8, 0.8) * std::max(0.4, std::fabs(r.car.speed) / 6);
        };
        Line tracks;
        for (size_t i = way.p.size(); i-- > 0;) tracks.push_back({way.p[i][0], way.p[i][1]});
        Follower f(tracks);
        while (ended < 0 && r.car.way < until) {
            if (sees && !f.steer(r.car, 3 + 0.5 * v, turn)) break;
            r.step(v, turn);
        }
        r.look = {};
        return ended >= 0;
    }
};

} // namespace ways

#endif
