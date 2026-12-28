/// The demo drive over many minutes: what it shows must be possible, smooth, varied and cheap.
#include "check.hpp"
#include "miles/demo.hpp"
#include "miles/surroundings.hpp"
#include <algorithm>
#include <array>
#include <ctime>
#include <map>
#include <set>
#include <thread>

using namespace miles;

namespace {

constexpr double kPicture = 1.0 / 60;

double cpuMs() {
    timespec t{};
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
    return static_cast<double>(t.tv_sec) * 1e3 + static_cast<double>(t.tv_nsec) * 1e-6;
}

bool finite(const LiveState& s) {
    bool ok = std::isfinite(s.ego.speed + s.ego.accel + s.ego.yaw_rate + s.ego.lateral + s.ego.heading) && !std::isnan(s.headway);
    for (const LaneLine* l : {&s.lanes.left, &s.lanes.right, &s.lanes.left2, &s.lanes.right2})
        ok = ok && std::isfinite(l->c0 + l->c1 + l->c2 + l->c3 + l->x_begin + l->x_end + l->confidence);
    for (const Track& o : s.tracks) ok = ok && std::isfinite(o.x + o.y + o.vx + o.vy + o.ax + o.sigma_x) && !std::isnan(o.ttc);
    return ok;
}

/// Counts what is wrong or remarkable during a long drive.
struct Watch {
    int bad_number = 0, not_demo = 0, unsorted = 0, twice = 0, out_of_sight = 0, jumps = 0, wrong_lead = 0,
        speed_jumps = 0, crossed_lines = 0, alert_without_cause = 0, pictures = 0;
    double least_speed = 1e9, top_speed = 0, sharpest = 0, no_lanes = 0;
    std::set<ObjClass> classes;
    std::set<int>      limits;
    int  lane_changes = 0, criticals = 0, uncertain = 0, limits_forgotten = 0;
    double first_warning = -1;
    LiveState last;

    void look(const LiveState& s, double dt) {
        ++pictures;
        bad_number += !finite(s);
        not_demo   += !s.demo || !s.ego.gps_ok || s.ego.lat != 0 || s.ego.lon != 0 || !s.pose.valid;
        std::set<uint32_t> ids;
        for (size_t i = 0; i < s.tracks.size(); ++i) {
            const Track& o = s.tracks[i];
            unsorted += i && o.x < s.tracks[i - 1].x;
            twice += o.id == 0 || !ids.insert(o.id).second;
            out_of_sight += o.x < -2.5f || o.x > 84;
            classes.insert(o.cls);
            uncertain += !o.reliable;
            for (const Track& b : last.tracks) {
                if (b.id != o.id) continue;
                const float mid_x = 0.5f * (o.vx + b.vx), mid_y = 0.5f * (o.vy + b.vy);
                const float most = b.unseen > 0 ? 0.6f : 0.12f;      // found again: may be corrected a little
                jumps += std::fabs(o.x - b.x - mid_x * static_cast<float>(dt)) > most || std::fabs(o.y - b.y - mid_y * static_cast<float>(dt)) > most;
            }
        }
        if (const Track* lead = s.lead()) {
            wrong_lead += !lead->in_path || !lead->reliable || lead->cls == ObjClass::PERSON;
            if (s.ego.speed > 1) wrong_lead += std::fabs(s.headway - std::max(lead->x, 0.0f) / s.ego.speed) > 0.05f;
        } else {
            wrong_lead += s.lead_id != 0 || std::isfinite(s.headway);
        }
        if (pictures > 1) speed_jumps += std::fabs(s.ego.speed - last.ego.speed) > 9 * static_cast<float>(dt);
        if (s.lanes.valid) {
            crossed_lines += s.lanes.left.at(10) > s.lanes.right.at(10) - 2.5f || s.lanes.left.c0 > 0.4f || s.lanes.right.c0 < -0.4f;
            if (last.lanes.valid) lane_changes += std::fabs(s.lanes.left.c0 - last.lanes.left.c0) > 2.5f;
        } else {
            no_lanes += dt;
        }
        if (s.alert.level != AlertLevel::NONE) {
            const bool known = std::any_of(s.tracks.begin(), s.tracks.end(), [&](const Track& o) { return o.id == s.alert.track; });
            alert_without_cause += s.alert.serial == 0 || (!known && s.t - s.alert.since < 0.4);
            if (s.alert.serial != last.alert.serial && first_warning < 0) first_warning = s.t;
        }
        criticals += s.alert.level == AlertLevel::CRITICAL && last.alert.level != AlertLevel::CRITICAL;
        if (s.limit.kmh) limits.insert(s.limit.kmh);
        limits_forgotten += last.limit.kmh && !s.limit.kmh;
        least_speed = std::min(least_speed, static_cast<double>(s.ego.speed));
        top_speed   = std::max(top_speed, static_cast<double>(s.ego.speed));
        sharpest    = std::max(sharpest, static_cast<double>(std::fabs(s.ego.yaw_rate)));
        last = s;
    }
};

/// The street beside the drive: complete, standing still and never in the way.
struct Street {
    std::set<ThingKind> kinds;
    std::set<LightColour> colours;
    std::shared_ptr<const Surroundings> last;
    int maps = 0, jumps = 0, compared = 0, in_the_way = 0, off_road = 0, bad = 0, arms = 0, crossings = 0, ran_red = 0, walkers = 0, headings = 0;
    double age = 0;

    static Surface under(const GroundMap& g, float x, float y) {
        const float c = std::cos(g.heading), s = std::sin(g.heading), dx = x - g.x, dy = y - g.y;
        const int row = static_cast<int>((c * dx + s * dy) / g.cell), column = static_cast<int>((c * dy - s * dx) / g.cell);
        return row < 0 || column < 0 || row >= g.rows || column >= g.columns ? Surface::OTHER : static_cast<Surface>(g.surface[static_cast<size_t>(row * g.columns + column)]);
    }

    /// Where something lies in the axes that do not move.
    static std::array<double, 3> lies(const Surroundings& a, const Thing& o) {
        const double h = static_cast<double>(a.turned), x = static_cast<double>(o.x), y = static_cast<double>(o.y);
        return {a.u + std::cos(h) * x - std::sin(h) * y, a.v + std::sin(h) * x + std::cos(h) * y, h + static_cast<double>(o.heading)};
    }

    void look(const LiveState& s) {
        CHECK(s.around != nullptr);
        if (!s.around) return;
        age = std::max(age, s.t - s.around->t);
        for (const Track& o : s.tracks) {
            headings += o.heading_sigma < 1;
            walkers  += o.cls == ObjClass::PERSON && std::fabs(o.y) > 5;
            bad += !std::isfinite(o.heading) || (o.cls == ObjClass::CAR && (o.body.length < 3 || o.body.length > 7));
        }
        if (s.around == last) return;
        const Surroundings& a = *s.around;
        ++maps;
        const GroundMap& g = *a.ground;
        bad += g.surface.size() != static_cast<size_t>(g.rows * g.columns) || g.sure.size() != g.surface.size() || (last && g.version == last->ground->version);
        for (float x : {0.0f, 5.0f, 15.0f}) {
            const Surface u = under(g, x, 0);
            off_road += u != Surface::ROAD && u != Surface::MARKING && u != Surface::CROSSING;
            crossings += u == Surface::CROSSING;
        }
        arms += static_cast<int>(a.arms.size());
        for (const RoadEdge* e : {&a.left, &a.right}) {
            bad += e->points.size() < 15 || e->points.size() != e->open.size();
            for (size_t i = 0; i < e->points.size(); ++i) if (std::fabs(e->points[i].x) < 3) in_the_way += e == &a.left ? e->points[i].y > -1 : e->points[i].y < 1;
        }
        std::set<uint32_t> ids;
        for (const Thing& o : a.things) {
            kinds.insert(o.kind);
            if (o.kind == ThingKind::TRAFFIC_LIGHT) colours.insert(o.colour);
            bad += !ids.insert(o.id).second || !std::isfinite(o.x + o.y + o.heading + o.width + o.height) || o.confidence < 0 || o.confidence > 1;
            in_the_way += std::fabs(o.x) < 6 && std::fabs(o.y) < 1.5f;
        }
        if (last) {
            const Surroundings& before = *last;
            const double way = std::hypot(a.u - before.u, a.v - before.v), speed = static_cast<double>(s.ego.speed);
            jumps += std::fabs(way - speed * (a.t - before.t)) > 0.4;
            for (const Thing& o : a.things) for (const Thing& b : before.things) {
                if (o.id != b.id) continue;
                ++compared;
                const auto [u0, v0, h0] = lies(before, b);
                const auto [u1, v1, h1] = lies(a, o);
                jumps += std::hypot(u1 - u0, v1 - v0) > 0.05 || std::fabs(std::remainder(h1 - h0, 6.283185307)) > 0.01;
                ran_red += o.kind == ThingKind::TRAFFIC_LIGHT && o.y > 0 && o.colour == LightColour::RED && b.x > 1 && o.x < -1.5f && s.ego.speed > 3;
            }
        }
        last = s.around;
    }
};

void longDrive(uint32_t seed, double seconds) {
    DemoDrive demo(seed);
    Watch w;
    Street street;
    LiveState s;
    for (double t = 0; t < seconds; t += kPicture) {
        if (!demo.stateAt(t, s)) { CHECK(!"the demo ended"); return; }
        w.look(s, kPicture);
        street.look(s);
    }
    std::printf("street: %d maps, %d things compared, %d jumps, %d in the way, %d off the road, %d wrong, %d arms, %d walkers\n", street.maps, street.compared, street.jumps,
                street.in_the_way, street.off_road, street.bad, street.arms, street.walkers);
    CHECK(street.maps > 4.5 * seconds && street.age < 0.22);
    CHECK(street.jumps == 0 && street.compared > 10000);
    CHECK(street.in_the_way == 0 && street.off_road == 0 && street.bad == 0 && street.ran_red == 0);
    CHECK(street.arms > 200 && street.crossings > 3 && street.walkers > 1000 && street.headings > 10000);
    CHECK(street.kinds.size() == 6);                                            // all but bare posts
    CHECK(street.colours.count(LightColour::RED) && street.colours.count(LightColour::GREEN));
    CHECK(w.bad_number == 0);
    CHECK(w.not_demo == 0);
    CHECK(w.unsorted == 0);
    CHECK(w.twice == 0);
    CHECK(w.out_of_sight == 0);
    CHECK(w.jumps == 0);
    CHECK(w.wrong_lead == 0);
    CHECK(w.speed_jumps == 0);
    CHECK(w.crossed_lines == 0);
    CHECK(w.alert_without_cause == 0);
    // Something to see for everybody.
    CHECK(w.least_speed < 0.3);
    CHECK(w.top_speed > 105 / 3.6);
    CHECK(w.sharpest > 0.03);
    CHECK(w.no_lanes > 5);
    CHECK(w.lane_changes >= 2);
    CHECK(w.criticals >= 1);
    CHECK(w.first_warning > 20 && w.first_warning < 100);
    CHECK(w.uncertain > 100);
    CHECK(w.limits_forgotten >= 5);             // on a new road the old limit does not count
    CHECK(w.limits.count(50) && w.limits.count(80) && w.limits.count(120));
    CHECK(w.classes.count(ObjClass::CAR) && w.classes.count(ObjClass::TRUCK) && w.classes.count(ObjClass::PERSON));
}

bool same(const LiveState& a, const LiveState& b) {
    if (a.tracks.size() != b.tracks.size() || a.lead_id != b.lead_id || std::fabs(a.ego.speed - b.ego.speed) > 1e-3f) return false;
    for (size_t i = 0; i < a.tracks.size(); ++i)
        if (a.tracks[i].id != b.tracks[i].id || std::fabs(a.tracks[i].x - b.tracks[i].x) > 0.01f) return false;
    return true;
}

/// Lets a drive run to `t` in steps of `dt`.
LiveState runTo(DemoDrive& d, double from, double t, double dt) {
    LiveState s;
    for (int i = 0; from + i * dt < t; ++i) d.stateAt(from + i * dt, s);
    d.stateAt(t, s);
    return s;
}

void repeatable() {
    DemoDrive a(5), b(5), c(6);
    const LiveState at_60 = runTo(a, 0, 95, 1.0 / 60), at_10 = runTo(b, 0, 95, 0.1), other = runTo(c, 0, 95, 1.0 / 60);
    CHECK(same(at_60, at_10));                 // does not depend on how often it is asked
    CHECK(!same(at_60, other));
}

void timeJumps() {
    DemoDrive demo(3);
    LiveState s = runTo(demo, 0, 12, kPicture), next;
    const float speed = s.ego.speed;
    CHECK(speed > 15);

    LiveState untouched;
    untouched.t = 77;
    CHECK(!demo.stateAt(NAN, untouched) && !demo.stateAt(INFINITY, untouched) && !demo.stateAt(-INFINITY, untouched));
    CHECK(untouched.t == 77);

    // Slightly older time, as asked by a second thread: everything a little further back.
    CHECK(demo.stateAt(11.9, next));
    CHECK(next.t == 11.9 && next.tracks.size() == s.tracks.size());
    for (size_t i = 0; i < std::min(s.tracks.size(), next.tracks.size()); ++i) NEAR(next.tracks[i].x, s.tracks[i].x - 0.1f * s.tracks[i].vx, 0.02);

    double t = 12;
    for (const double jump : {3600.0, 1e7, -1e7, -4000.0, 0.0}) {
        t += jump;
        const double begin = cpuMs();
        CHECK(demo.stateAt(t, next));
        CHECK(cpuMs() - begin < 25);           // it goes on where it was instead of catching up
        CHECK(next.t == t && finite(next));
        NEAR(next.ego.speed, s.ego.speed, 3);
        s = runTo(demo, t, t + 1, kPicture);
        t += 1;
    }
    for (double u = t; u < t + 5; u += 1) CHECK(demo.stateAt(u, s) && finite(s));      // slow callers get something as well
}

void cheap() {
    DemoDrive demo(4);
    LiveState s;
    std::vector<double> times;
    for (double t = 0; t < 240; t += kPicture) {
        const double begin = cpuMs();
        demo.stateAt(t, s);
        times.push_back(cpuMs() - begin);
    }
    std::sort(times.begin(), times.end());
    const double middle = times[times.size() / 2], high = times[times.size() * 999 / 1000];
    std::printf("stateAt: median %.3f ms, 99.9 %% below %.3f ms, longest %.3f ms\n", middle, high, times.back());
    CHECK(middle < 0.5);
    CHECK(high < 4);
}

void manyThreads() {
    DemoDrive demo(2);
    int good[2] = {};
    const auto ask = [&](int who, double dt) {
        LiveState s;
        for (double t = 0; t < 20; t += dt) good[who] += demo.stateAt(t, s) && finite(s) && s.t == t;
    };
    std::thread other(ask, 1, 0.01);
    ask(0, 0.01);
    other.join();
    CHECK(good[0] == good[1] && good[0] >= 2000);
}

} // namespace

int main() {
    longDrive(1, 600);
    longDrive(42, 600);
    repeatable();
    timeJumps();
    cheap();
    manyThreads();
    return REPORT();
}
