#ifndef MILES_TEST_OFFROAD_QUARRY_HPP
#define MILES_TEST_OFFROAD_QUARRY_HPP

/// A recorded drive through a quarry with true places to the centimetre; GPS and SLAM are made from them with the errors that were measured.
#include "offroad/drives.hpp"
#include "offroad/way_points.hpp"
#include "offroad/ways.hpp"

namespace quarry {

using namespace ways;
using drives::Table;
using drives::at;

struct Quarry {
    Table imu, place;
    std::vector<SlamPose> held;                     ///< 20 per second: turning by the gyroscope, as the tilt meter gives it to the way back
    Table heading;                                  ///< t, true direction of the nose (unwrapped), clockwise from north

    explicit Quarry(const std::string& f) : imu(drives::table(f + "/imu.csv")), place(drives::table(f + "/truth_pose.csv")) {
        TiltMeter m;
        Table course;                               // t, direction by the gyroscope, course against it, how much that is worth
        double last = 0, sum = 0;
        for (size_t i = 0; i < imu.size(); ++i) {
            const auto& r = imu[i];
            feed(m, r);
            if (i % 20) continue;
            held.push_back(m.held(r[0]));
            const double h = static_cast<double>(levelHeading(held.back()));
            sum += wrap(h - last);
            last = h;
            const double dn = at(place, r[0] + 0.5, 5) - at(place, r[0] - 0.5, 5), de = at(place, r[0] + 0.5, 4) - at(place, r[0] - 0.5, 4), v = std::hypot(dn, de);
            course.push_back({r[0], sum, wrap(std::atan2(de, dn) - sum), v > 0.7 ? v : 0});
        }
        for (const auto& r : course) {              // the middle over 40 s, two rounds so that backwards and side slip fall out
            double c = 0;
            for (int round = 0; round < 3; ++round) {
                double x = 0, y = 0;
                for (const auto& q : course) if (std::fabs(q[0] - r[0]) < 20 && (round == 0 || std::fabs(wrap(q[2] - c)) < (round == 1 ? 0.6 : 0.25))) { x += q[3] * std::cos(q[2]); y += q[3] * std::sin(q[2]); }
                c = std::atan2(y, x);
            }
            if (!heading.empty()) c = heading.back()[2] + wrap(c - heading.back()[2]);
            heading.push_back({r[0], r[1] + c, c});
        }
    }
    static void feed(TiltMeter& m, const drives::Row& r) {
        m.gyro(r[0], {static_cast<float>(r[4]), static_cast<float>(r[5]), static_cast<float>(r[6])});
        m.accel(r[0], {static_cast<float>(r[1]), static_cast<float>(r[2]), static_cast<float>(r[3])});
    }
    double north(double t) const { return at(place, t, 5); }
    double east(double t) const { return at(place, t, 4); }
    double nose(double t) const { return at(heading, t, 1); }
};

/// The true places of the recorded points that the guide leads back along. Which detours it cuts is its own choice (test_way_shapes looks
/// at that); here counts whether distance and arrow are right for the way it has chosen.
struct Ideal {
    std::vector<std::array<double, 2>> places;      ///< Of every recorded point
    offroad::Route route;
    /// `left`: so far it is home from where the guide begins. Beside an older part of the way that is not the end of the way, but there.
    void build(const std::vector<uint32_t>& home, double n, double e, double left) {
        std::vector<offroad::Mark> marks;
        const auto add = [&](double x, double y) {
            offroad::Mark m;
            m.p.x = static_cast<float>(x); m.p.y = static_cast<float>(y);
            m.fix = 1000;                           // so uncertain that nothing is cut
            m.alone = true;
            m.before = static_cast<int32_t>(marks.size()) - 1;
            marks.push_back(m);
        };
        double length = 0;
        for (size_t k = 0; k < home.size() && length < left; ++k) {
            if (k > 0) length += std::hypot(places[home[k]][0] - places[home[k - 1]][0], places[home[k]][1] - places[home[k - 1]][1]);
            add(places[home[k]][0], places[home[k]][1]);
        }
        add(n, e);
        route.build(marks, static_cast<int32_t>(marks.size()) - 1);
    }
    /// The place where the car really drives home along the way: it is within 5 m and has gone the same direction for 10 m. Of several
    /// passages the one the guide means. False: the driver goes his own way.
    bool follows(double n, double e, double dn, double de, double left, double& along) const {
        double best = 1e9;
        const double course = std::atan2(de, dn);
        for (double a = 0; a < route.length(); a += 1) {
            const auto s = route.at(a);
            if (std::hypot(s.x - n, s.y - e) > 5) continue;
            const auto before = route.at(std::min(route.length(), a + 5)), after = route.at(std::max(0.0, a - 5));
            if (std::fabs(wrap(std::atan2(after.y - before.y, after.x - before.x) - course)) > 35 * kDegree) continue;
            const double off = std::fabs(a - left) + 5 * std::hypot(s.x - n, s.y - e);
            if (off < best) { best = off; along = a; }
        }
        return best < 1e9;
    }
};

enum class Source { OFF, DRIFTS, STORED };

/// The way back while a car drives through true places: makes fixes and poses, asks the guide, compares.
struct Session {
    Source kind;
    std::mt19937 rng;
    std::normal_distribution<double> g;
    WayMemory way;
    Ideal ideal;
    bool gps_on = true, back = false;
    double h0 = 0, t0 = 0, size = 1, drift = 0, slow_n = 0, slow_e = 0;     ///< 2 % and 1 degree per 100 s; GPS wanders by 2.5 m
    double ln = 0, le = 0, x = 0, y = 0, driven = 0, true_way = 0, stood = 0;
    SlamPose pose;
    WayGuide guide;

    Session(Source k, unsigned seed) : kind(k), rng(seed) { size = 1 + 0.02 * g(rng); drift = kDegree / 100 * g(rng); slow_n = 2.5 * g(rng); slow_e = 2.5 * g(rng); }

    void begin(double t, double n, double e, double nose) { t0 = t; h0 = nose; ln = n; le = e; }

    /// Every 0.1 s. `held`: turning known from the gyroscope when there is no SLAM. `speed`: true velocity, north and east.
    void step(double t, double n, double e, double nose, const SlamPose& held, const double* speed, bool fix) {
        const double dn = n - ln, de = e - le, moved = std::hypot(dn, de);
        true_way += moved;
        ln = n; le = e;
        pose = held;
        if (kind == Source::DRIFTS) {
            const double bend = drift * (t - t0), h = bend - h0;
            x += size * (std::cos(h) * dn - std::sin(h) * de);
            y += size * (std::sin(h) * dn + std::cos(h) * de);
            tracking(t, x, y, 0, quaternion(wrap(nose - h0 + bend), 0, 0), size * moved);
        }
        if (fix && gps_on && kind != Source::STORED) fixHere(t, n, e, speed);
        way.add(pose);
        if (!back) while (ideal.places.size() < way.line()->points.size()) ideal.places.push_back({n, e});
        guide = way.guide(pose);
    }
    /// A stored track has come to its end: from its last place on the truth again, with the usual drift.
    void goOnDrifting(double t, double nose) {
        kind = Source::DRIFTS;
        x = pose.place[0]; y = pose.place[1];
        h0 = nose - static_cast<double>(levelHeading(pose)) + drift * (t - t0);
    }
    void tracking(double t, double px, double py, double pz, const std::array<double, 4>& turn, double moved) {
        pose = SlamPose();
        pose.t = t; pose.state = SlamState::TRACKING;
        pose.place = {px, py, pz};
        pose.turn = turn;
        pose.way = driven += moved;
        pose.speed = {static_cast<float>(moved / 0.1), 0, 0};
        pose.heading_sigma = static_cast<float>(std::max(0.5, 0.04 * (t - t0)) * kDegree);
        pose.speed_sigma = 0.1f;
        pose.place_sigma = static_cast<float>(0.3 + 0.03 * driven);
        pose.standing = moved < 0.005;
    }
    void fixHere(double t, double n, double e, const double* speed) {
        const double keep = std::exp(-1.0 / 60);
        slow_n = keep * slow_n + 2.5 * std::sqrt(1 - keep * keep) * g(rng);
        slow_e = keep * slow_e + 2.5 * std::sqrt(1 - keep * keep) * g(rng);
        offroad::MapMetres map;
        map.begin(47.299, -72.2233);
        GpsFix f;
        f.t = t;
        map.from(n + slow_n + 0.5 * g(rng), e + slow_e + 0.5 * g(rng), f.lat, f.lon);
        const double vn = speed[0] + 0.2 * g(rng), ve = speed[1] + 0.2 * g(rng);
        f.speed = static_cast<float>(std::hypot(vn, ve));
        f.heading = static_cast<float>(std::atan2(ve, vn));
        f.accuracy = 5; f.speed_accuracy = 0.5f;
        f.has_speed = true; f.has_heading = f.speed > 0.5f;
        way.gps(f, pose);
    }
    void turnRound() {
        back = true;
        way.goBack(true);
        guide = way.guide(pose);
        ideal.build(way.line()->home, ln, le, 1e9);
        const double left = static_cast<double>(guide.left);
        if (ideal.route.length() > left + 50) ideal.build(way.line()->home, ln, le, left);      // the driver follows the arrow
    }
    /// Direction from the nose to where the arrow should point, when the car is truly at `along`.
    double arrow(double n, double e, double nose, double along) const {
        auto aim = ideal.route.at(along);
        for (double a = along; a > 0 && std::hypot(aim.x - n, aim.y - e) < 12; aim = ideal.route.at(a -= 1)) {}
        return wrap(std::atan2(aim.y - e, aim.x - n) - nose);
    }
};

struct Result {
    Spread across, arrow, left, sure;
    double way = 0, left0 = 0, true0 = 0, ended = -1;
    int looks = 0, truly = 0, on = 0, unsure = 0;
    void add(const Session& s, double n, double e, double nose, double along) {     ///< The car is truly on the way, at `along`
        ++truly;
        if (s.guide.state != WayState::ON_WAY) return;
        ++on;
        const auto spot = s.ideal.route.nearest(n, e, along - 5, along + 5, along);
        across.add(static_cast<double>(s.guide.aside) - spot.aside);
        sure.add((static_cast<double>(s.guide.aside) - spot.aside) / static_cast<double>(s.guide.sigma));
        left.add(static_cast<double>(s.guide.left) - spot.along);
        arrow.add(wrap(static_cast<double>(s.guide.arrow) - s.arrow(n, e, nose, spot.along)) / kDegree);
    }
};

inline double middle(std::vector<double> v) { std::sort(v.begin(), v.end()); return v.empty() ? NAN : v[v.size() / 2]; }

/// The middle of several drives.
struct Middle {
    std::vector<double> across, arrow90, arrow98, left, left_part, ended, sure;
    int there = 0, all = 0, unsure = 0, looks = 0, on = 0, truly = 0;
    void add(Result r) {
        across.push_back(r.across.at(.9)); arrow90.push_back(r.arrow.at(.9)); arrow98.push_back(r.arrow.at(.98)); left.push_back(r.left.at(.9)); sure.push_back(r.sure.at(.9));
        left_part.push_back(r.left.at(.9) / (0.05 * r.true0 + 15));
        if (r.ended >= 0) { ended.push_back(r.ended); ++there; }
        ++all; unsure += r.unsure; looks += r.looks; on += r.on; truly += r.truly;
    }
    void tell(const char* name) const {
        std::printf("%-34s middle of %d: across %.1f m (90 %%), arrow %.0f / %.0f deg (90 / 98 %%), left %.0f m (90 %%), off by %.1f sigmas (90 %%), arrived %d at %.0f m, unsure %.1f %%, arrow shown in %d of %d looks on the way\n", name, all,
                    middle(across), middle(arrow90), middle(arrow98), middle(left), middle(sure), there, middle(ended), 100.0 * unsure / std::max(1, looks), on, truly);
    }
};

inline void tell(const char* name, double from, double turn, Result r) {
    std::printf("  %-32s %3.0f to %3.0f s: way %3.0f m, left %3.0f m (true %3.0f); across %.1f / %.1f m, arrow %.0f / %.0f / %.0f deg (50 / 90 / 98 %%), left off by %.0f m, %s %.0f m, %d looks, %d truly on the way, %d with arrow, unsure %d, off by %.1f sigmas\n", name, from, turn,
                r.way, r.left0, r.true0, r.across.at(.5), r.across.at(.9), r.arrow.at(.5), r.arrow.at(.9), r.arrow.at(.98), r.left.at(.9), r.ended >= 0 ? "arrived at" : "not there", r.ended, r.looks, r.truly, r.on, r.unsure, r.sure.at(.9));
}

} // namespace quarry

#endif
