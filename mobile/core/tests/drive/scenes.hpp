#ifndef MILES_TESTS_SCENES_HPP
#define MILES_TESTS_SCENES_HPP

/**
 * Scripted traffic situations as the camera would report them: pictures at 10 per
 * second with noise and dropouts, in between extrapolated to the display rate.
 */

#include "miles/warnings.hpp"
#include "../../src/drive/state_math.hpp"
#include <algorithm>
#include <cmath>
#include <deque>
#include <functional>
#include <random>
#include <vector>

namespace scenes {

using namespace miles;

constexpr float kmh(float v) { return v / 3.6f; }
using Script = std::function<float(float t)>;
inline Script always(float v) { return [v](float) { return v; }; }

/// Slowly wandering error of a filter output.
class Wander {
public:
    float next(float sigma, float memory, float dt, std::mt19937& random) {
        const float keep = std::exp(-dt / memory);
        return value_ = keep * value_ + std::sqrt(1 - keep * keep) * sigma * normal_(random);
    }
private:
    float value_ = 0;
    std::normal_distribution<float> normal_{0, 1};
};

struct Actor {
    ObjClass cls = ObjClass::CAR;
    float  gap = 50, speed = 0;               ///< At the start
    Script accel = always(0), y = always(0);
    float  appears = 0, leaves = 1e9f;        ///< Visible between these times
    bool   reliable = true;
    std::function<bool(float t, float gap)> path;     ///< Empty: overlaps our lane

    float  way = 0, now_speed = 0;
    Wander range, rate, push, side;
    float  y_last = 0;
};

struct Shown { float t; AlertKind kind; AlertLevel level; };

class Scene {
public:
    float speed = kmh(50);                    ///< Own car at the start
    std::function<float(const Scene&)> driver = [](const Scene&) { return 0.0f; };    ///< Own acceleration
    std::vector<Actor> actors;
    Script curvature = always(0);
    std::function<void(LiveState&, float t)> edit = [](LiveState&, float) {};         ///< Last word on every picture
    WarningSettings settings;
    float  display_rate = 30, noise = 1, dropouts = 0.1f, slope_noise = 0.15f;
    float  latency = 0;                       ///< From the exposure of a picture to its result [s]
    uint32_t seed = 1;

    // While and after running.
    float t = 0, own = 0, way = 0;
    LiveState picture, now;
    std::vector<Shown> begins;                ///< Every new serial number
    std::vector<Shown> all;                   ///< Every displayed moment with an alert
    float contact = 1e9f;                     ///< When something in our lane was hit

    float trueGap(size_t i) const { return actors[i].gap + actors[i].way - way; }
    bool  alerted(AlertKind k) const { return now.alert.kind == k; }

    Scene& run(float seconds) {
        Warner warner;
        warner.configure(settings);
        std::mt19937 random(seed);
        std::uniform_real_distribution<float> chance(0, 1);
        own = speed;
        Wander own_noise;
        std::vector<float> unseen(actors.size(), 0), hidden(actors.size(), 0);
        for (Actor& a : actors) a.now_speed = a.speed;
        picture.pose.valid = true;
        picture.pose.progress = 1;
        const float dt = 0.1f;
        uint32_t serial = 0;
        double shown_until = 0;
        std::deque<LiveState> results;            // the last one that is finished, and those being worked on
        for (int n = 0; n < static_cast<int>(seconds / dt); ++n) {
            t = static_cast<float>(n) * dt;
            const float a = std::max(driver(*this), own > 0 ? -9.0f : 0.0f);
            LiveState s;
            s.t = 1000 + static_cast<double>(n) * 0.1;
            s.pose = picture.pose;
            s.ego.t = s.t;
            s.ego.speed = own;
            s.ego.speed_sigma = 0.2f;
            s.ego.accel = own > 0 || a > 0 ? a + own_noise.next(noise * slope_noise, 1, dt, random) : 0;
            s.lanes.curvature = curvature(t);
            s.lanes.valid = true;
            s.lanes.width = 3.5f;
            s.lanes.left.c0 = -1.75f; s.lanes.right.c0 = 1.75f;
            s.lanes.left.confidence = s.lanes.right.confidence = 0.9f;
            for (size_t i = 0; i < actors.size(); ++i) {
                Actor& o = actors[i];
                const float gap = trueGap(i), oa = o.accel(t), y = o.y(t);
                const float v = o.now_speed, vy = n ? (y - o.y_last) / dt : 0;
                o.y_last = y;
                if (std::fabs(y - s.lanes.pathAt(gap)) < 1.5f && gap <= 0 && gap > -5) contact = std::min(contact, t);
                if (t >= o.appears && t < o.leaves && gap > 0) {
                    Track k;
                    k.id = static_cast<uint32_t>(i) + 1;
                    k.cls = o.cls;
                    k.score = 0.8f;
                    k.width = o.cls == ObjClass::PERSON ? 0.5f : 1.8f;
                    const float r = o.range.next(0.04f, 2, dt, random), rv = o.rate.next(0.012f, 0.7f, dt, random);
                    const float ra = o.push.next(0.5f, 0.6f, dt, random), ry = o.side.next(0.004f, 0.6f, dt, random);
                    k.x = gap * (1 + noise * r);
                    k.vx = v - own + noise * rv * gap;
                    k.ax = oa - a + noise * ra;
                    k.y = y + noise * ry * gap;
                    k.vy = vy + noise * 0.3f * ry * gap;
                    k.sigma_x = 0.05f * k.x;
                    k.ttc = k.vx < -0.1f ? k.x / -k.vx : kInf;
                    // Dropouts: single pictures, and now and then half a second.
                    if (hidden[i] <= 0 && chance(random) < noise * dropouts) hidden[i] = chance(random) < 0.1f ? 0.5f : 0.1f;
                    if (hidden[i] > 0) { hidden[i] -= dt; unseen[i] += dt; } else unseen[i] = 0;
                    k.unseen = unseen[i];
                    k.age = t - std::max(0.0f, o.appears);
                    k.reliable = o.reliable && k.age > 0.7f && k.unseen < 0.35f;
                    k.in_path = o.path ? o.path(t, gap) : std::fabs(k.y - s.lanes.pathAt(k.x)) < 1.6f;
                    s.tracks.push_back(k);
                }
                o.now_speed = v < 0 ? v : std::max(0.0f, v + oa * dt);
                o.way += 0.5f * (v + o.now_speed) * dt;
            }
            std::sort(s.tracks.begin(), s.tracks.end(), [](const Track& p, const Track& q) { return p.x < q.x; });
            for (const Track& k : s.tracks)
                if (k.in_path && k.cls != ObjClass::PERSON && own + k.vx > -1.5f && !s.lead_id) { s.lead_id = k.id; s.headway = own > 1 ? k.x / own : kInf; }
            edit(s, t);
            picture = s;
            results.push_back(s);

            // The display runs on its own clock.
            for (; shown_until < s.t + 0.1 - 1e-6; shown_until += 1.0 / static_cast<double>(display_rate)) {
                if (shown_until < s.t) shown_until = s.t;
                while (results.size() > 1 && results[1].t + static_cast<double>(latency) <= shown_until + 1e-6) results.pop_front();
                now = results.front();
                now.t = shown_until;
                now.ego = s.ego;                 // the motion sensors do not wait for the camera
                const bool known = std::isfinite(s.ego.speed_sigma);
                if (known && own > 0) now.ego.speed = std::max(0.0f, own + a * static_cast<float>(now.t - s.t));
                now.perf.age = static_cast<float>(now.t - results.front().t);
                for (Track& k : now.tracks) {
                    if (known) advance(k, now.perf.age, results.front().ego, now.ego); else advance(k, now.perf.age);
                    if (k.unseen >= 0.6f) k.reliable = k.ttc_reliable = false;       // as the engine does
                }
                warner.update(now);
                const Alert& q = now.alert;
                const float at = static_cast<float>(now.t - 1000);
                if (q.kind != AlertKind::NONE) all.push_back({at, q.kind, q.level});
                if (q.kind != AlertKind::NONE && q.serial != serial) begins.push_back({at, q.kind, q.level});
                serial = q.serial;
            }
            if (contact < 1e8f) break;                   // what happens afterwards does not matter
            const float before = own;
            own = std::max(0.0f, own + a * dt);
            way += 0.5f * (before + own) * dt;
        }
        return *this;
    }

    int count(AlertKind k, AlertLevel least = AlertLevel::INFO) const {
        return static_cast<int>(std::count_if(begins.begin(), begins.end(), [&](const Shown& s) { return s.kind == k && s.level >= least; }));
    }
    /// Time of the first alert of this kind and level, or a very late time.
    float first(AlertKind k, AlertLevel least = AlertLevel::INFO) const {
        for (const Shown& s : all) if (s.kind == k && s.level >= least) return s.t;
        return 1e9f;
    }
    float last(AlertKind k) const {
        float r = -1;
        for (const Shown& s : all) if (s.kind == k) r = s.t;
        return r;
    }
};

inline Actor car(float gap, float speed, Script accel = always(0), Script y = always(0)) {
    Actor a;
    a.gap = gap;
    a.speed = speed;
    a.accel = std::move(accel);
    a.y = std::move(y);
    return a;
}
/// Zero before `begin`, then `v` until `end`.
inline Script between(float begin, float end, float v) { return [=](float t) { return t >= begin && t < end ? v : 0.0f; }; }
/// Moves from `a` to `b` smoothly.
inline Script glide(float begin, float end, float a, float b) {
    return [=](float t) {
        const float u = std::clamp((t - begin) / (end - begin), 0.0f, 1.0f);
        return a + (b - a) * u * u * (3 - 2 * u);
    };
}

} // namespace scenes

#endif
