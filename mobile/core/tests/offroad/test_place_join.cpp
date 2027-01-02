/// Joins odometry and map: made-up drives with known errors, and the recorded quarry (MILES_OFFROAD) with a wandering GPS.
#include "check.hpp"
#include "offroad/quarry.hpp"

using namespace quarry;

namespace {

struct Joined {
    PlaceJoin join;
    offroad::MapMetres map;
    std::mt19937 rng;
    std::normal_distribution<double> g;
    double slow_n, slow_e;
    explicit Joined(unsigned seed) : rng(seed), slow_n(0), slow_e(0) { map.begin(47.299, -72.2233); slow_n = 2.5 * g(rng); slow_e = 2.5 * g(rng); }
    void fix(const SlamPose& p, double n, double e, double speed, double course, double jump = 0) {
        const double keep = std::exp(-1.0 / 60);
        slow_n = keep * slow_n + 2.5 * std::sqrt(1 - keep * keep) * g(rng);
        slow_e = keep * slow_e + 2.5 * std::sqrt(1 - keep * keep) * g(rng);
        GpsFix f;
        f.t = p.t;
        map.from(n + slow_n + 0.5 * g(rng) + jump, e + slow_e + 0.5 * g(rng), f.lat, f.lon);
        f.speed = static_cast<float>(std::fabs(speed + 0.2 * g(rng)));
        f.heading = static_cast<float>(course + 0.2 * g(rng) / std::max(0.5, speed));
        f.accuracy = 5; f.speed_accuracy = 0.5f; f.altitude = 640;
        f.has_speed = f.has_altitude = true; f.has_heading = speed > 0.5;
        join.add(f, p);
    }
    double off(const SlamPose& p, double n, double e) const {
        const MapPlace m = join.place(p);
        if (!m.known) return 1e9;
        double a, b;
        map.to(m.lat, m.lon, a, b);
        return std::hypot(a - n, b - e);
    }
};

/// A car on a wavy way, exactly known.
struct Walker {
    SlamPose p;
    double n = 0, e = 0, heading = 0.7, h0 = 1.9, way = 0;
    Walker() { p.state = SlamState::TRACKING; p.heading_sigma = 0.01f; p.place_sigma = 0.3f; p.speed_sigma = 0.1f; }
    void step(double dt, double v) {
        way += v * dt;
        heading = 0.7 + 1.2 * std::sin(way / 60);
        n += v * dt * std::cos(heading);
        e += v * dt * std::sin(heading);
        p.t += dt;
        p.place = {std::cos(h0) * n + std::sin(h0) * e, -std::sin(h0) * n + std::cos(h0) * e, 0};
        p.turn = quaternion(wrap(heading - h0), 0, 0);
        p.way = way;
        p.speed = {static_cast<float>(v * std::cos(heading - h0)), static_cast<float>(v * std::sin(heading - h0)), 0};
    }
};

struct Made { double off90, turned90, hop; };

Made madeUp(unsigned seed) {
    Joined j(seed);
    Walker w;
    Spread off, turned, moved;
    int known_at = -1;
    double lat = 0, lon = 0;
    for (int i = 0; i < 4000; ++i) {
        w.step(0.1, 5);
        const double t = 0.1 * i;
        if (i % 10 == 0) j.fix(w.p, w.n, w.e, 5, w.heading);
        const MapPlace m = j.join.place(w.p);
        if (m.known && known_at < 0) { known_at = i; CHECK(w.way > 25 && w.way < 60); }
        if (t < 60 || !m.known) continue;
        off.add(j.off(w.p, w.n, w.e));
        turned.add(wrap(static_cast<double>(m.heading) - w.heading) / kDegree);
        double a, b, c, d;
        if (lat != 0) { j.map.to(lat, lon, a, b); j.map.to(m.lat, m.lon, c, d); moved.add(std::hypot(c - a, d - b) - 0.5); }
        lat = m.lat; lon = m.lon;
    }
    const Made made{off.at(.9), turned.at(.9), moved.at(1)};
    // Back from the map to the level axes.
    const MapPlace m = j.join.place(w.p);
    double x, y;
    CHECK(j.join.level(m.lat, m.lon, x, y));
    CHECK(std::hypot(x - w.p.place[0], y - w.p.place[1]) < 0.05);
    // Nonsense is left alone.
    GpsFix bad;
    bad.t = w.p.t; bad.lat = NAN; bad.lon = 7;
    j.join.add(bad, w.p);
    bad.lat = 47; bad.accuracy = -1;
    j.join.add(bad, SlamPose());
    CHECK(j.off(w.p, w.n, w.e) < 8);
    // No fixes for a while: the circle grows by 2 % of the way.
    const float before = j.join.place(w.p).sigma;
    for (int i = 0; i < 1000; ++i) w.step(0.1, 5);
    const MapPlace later = j.join.place(w.p);
    CHECK(later.known && later.estimated && later.sigma > before + 3);
    CHECK(j.off(w.p, w.n, w.e) < 2 * static_cast<double>(later.sigma));
    j.join.reset();
    CHECK(!j.join.place(w.p).known && !j.join.level(47, 11, x, y));
    return made;
}

void recorded(const Quarry& q) {
    std::vector<double> ninety, fifty, turned90, hop;
    unsigned seed = 1;
    for (const double from : {58.0, 90.0, 120.0, 150.0, 180.0, 210.0, 240.0}) {
        Joined j(seed), clean(seed);
        Session s(Source::DRIFTS, seed++);
        s.begin(from, q.north(from), q.east(from), q.nose(from));
        Spread off, turned;
        double most = 0;
        const double reflection = from + 90;
        size_t n = 0;
        for (size_t i = 0; i < q.held.size(); i += 2, ++n) {
            const double t = q.held[i].t;
            if (t < from) { n = 0; continue; }
            if (t > from + 160) break;
            const double north = q.north(t), east = q.east(t), v[2] = {(q.north(t) - q.north(t - 0.5)) * 2, (q.east(t) - q.east(t - 0.5)) * 2};
            s.step(t, north, east, q.nose(t), q.held[i], v, false);
            const auto place = s.pose.place;
            if (n % 10 == 0) {
                const double speed = std::hypot(v[0], v[1]), course = std::atan2(v[1], v[0]);
                clean.fix(s.pose, north, east, speed, course);
                j.fix(s.pose, north, east, speed, course, t > reflection && t < reflection + 10 ? 200 : 0);
            }
            CHECK(place == s.pose.place);
            if (clean.join.place(s.pose).known && t > from + 40) { off.add(clean.off(s.pose, north, east)); turned.add(wrap(static_cast<double>(clean.join.place(s.pose).heading) - q.nose(t)) / kDegree); }
            if (t > reflection && t < reflection + 30) {        // against the same drive without the reflection
                const MapPlace a = clean.join.place(s.pose), b = j.join.place(s.pose);
                double an, ae, bn, be;
                j.map.to(a.lat, a.lon, an, ae);
                j.map.to(b.lat, b.lon, bn, be);
                most = std::max(most, a.known && b.known ? std::hypot(an - bn, ae - be) : 1e9);
            }
        }
        std::printf("  from %.0f s: off by %.1f / %.1f m (50 / 90 %%), direction %.1f / %.1f deg, a jump of 200 m for 10 s moves it by %.1f m\n", from, off.at(.5), off.at(.9), turned.at(.5), turned.at(.9), most);
        fifty.push_back(off.at(.5)); ninety.push_back(off.at(.9)); turned90.push_back(turned.at(.9)); hop.push_back(most);
    }
    std::printf("quarry, middle of 7: off by %.1f / %.1f m (50 / 90 %%), direction %.1f deg (90 %%), jump moves it by %.1f m\n", middle(fifty), middle(ninety), middle(turned90), middle(hop));
    CHECK(middle(ninety) < 5);
    CHECK(middle(hop) < 3);
}

} // namespace

int main() {
    std::vector<double> off, turned, hop;
    for (unsigned seed = 1; seed <= 7; ++seed) { const Made m = madeUp(seed); off.push_back(m.off90); turned.push_back(m.turned90); hop.push_back(m.hop); }
    std::printf("made up, middle of 7: off by %.1f m, direction %.1f deg (90 %%), shown place hops at most %.2f m in 0.1 s\n", middle(off), middle(turned), middle(hop));
    CHECK(middle(off) < 5 && middle(turned) < 3 && middle(hop) < 0.5);
    if (const char* folder = drives::folder()) recorded(Quarry(std::string(folder) + "/fomo_quarry"));
    return REPORT();
}
