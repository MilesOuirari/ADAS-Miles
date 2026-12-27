/**
 * @file test_environment.cpp
 * @brief Drives the environment model with a scripted ego vehicle through all
 *        scenarios and checks the guarantees the rest of the system relies on.
 *
 * Usage: test_environment [seeds-per-scenario] [-v]
 */

#include "swc/EnvironmentModelSWC.hpp"
#include "swc/ScenarioSWC.hpp"
#include "world/RoadMath.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <map>
#include <set>
#include <string>
#include <vector>

static int tests_passed = 0;
static int tests_total  = 0;

#define TEST(name) \
    do { tests_total++; std::cout << "  [TEST] " << name << "... " << std::flush; } while(0)
#define PASS() \
    do { tests_passed++; std::cout << "PASS" << std::endl; } while(0)
#define ASSERT_TRUE(expr) \
    do { if (!(expr)) { std::cout << "FAIL: " #expr << std::endl; return; } } while(0)
#define ASSERT_GE(a, b) \
    do { if (!((a) >= (b))) { std::cout << "FAIL: " #a " = " << (a) << ", expected >= " << (b) << std::endl; return; } } while(0)
#define ASSERT_LE(a, b) \
    do { if (!((a) <= (b))) { std::cout << "FAIL: " #a " = " << (a) << ", expected <= " << (b) << std::endl; return; } } while(0)
#define ASSERT_CLEAN(problems) \
    do { if (!(problems).empty()) { \
        std::cout << "FAIL" << std::endl; \
        for (const auto& p : (problems)) std::cout << "         " << p.second.count << "x " << p.first << ", first: " << p.second.first << std::endl; \
        return; } } while(0)

using namespace adas;

namespace {

constexpr float32 kDt = 1.0f / 60.0f;

int  seeds   = 4;
bool verbose = false;

// ─── The ego vehicle, driven by a script ───────────────────────────────────

enum class Script {
    CRUISE,       ///< Keeps lane 2 and a safe distance, obeys lights and crossings
    HARD_BRAKE,   ///< The same, but brakes to a standstill with 9 m/s² every now and then
    STAND,        ///< Stops right after the start and never moves again
    WEAVE,        ///< Changes lanes to and fro whenever there is a reasonable gap
    OVERTAKE      ///< Changes to the left behind slow vehicles, returns to lane 2 afterwards
};
constexpr Script      kScripts[]     = { Script::CRUISE, Script::HARD_BRAKE, Script::STAND, Script::WEAVE, Script::OVERTAKE };
constexpr const char* kScriptNames[] = { "cruising", "hard braking", "standing", "weaving", "overtaking" };

class ScriptedEgo {
public:
    explicit ScriptedEgo(Script script) : script_(script) {}

    void reset(const ScenarioConfig& cfg) {
        *this  = ScriptedEgo(script_);
        v_     = cfg.initial_speed / 3.6f;
        cruise_ = v_;
    }

    void step(const ObjectList& objects, const RoadFeatures& road) {
        time_ += kDt;
        if (script_ == Script::WEAVE || script_ == Script::OVERTAKE) changeLanes(objects, road);

        a_ = wantedAccel(objects, road);
        const float32 v = std::max(0.0f, v_ + a_ * kDt);
        a_  = (v - v_) / kDt;
        s_ += 0.5f * (v + v_) * kDt;
        v_  = v;

        float32 d = laneCenter(lane_);
        if (target_ != lane_ && signal_time_ <= 0.0f) {
            progress_ += kDt * std::min(0.25f, 0.2f * v_ / 6.6f);
            const float32 u = std::min(progress_, 1.0f);
            d += (laneCenter(target_) - d) * u * u * u * (u * (6.0f * u - 15.0f) + 10.0f);
            if (progress_ >= 1.0f) lane_ = target_;
        }
        v_lat_ = (d - d_) / kDt;
        d_     = d;
    }

    EgoState state(const ScenarioConfig& cfg) const {
        EgoState e;
        e.speed_kph     = v_ * 3.6f;
        e.speed_limit   = cfg.speed_limit;
        e.world_y       = s_;
        e.lane_x        = d_;
        e.accel         = a_;
        e.lateral_speed = v_lat_;
        e.yaw           = std::atan2(v_lat_, std::max(v_, 1.0f));
        e.braking       = a_ < -0.7f;
        e.indicator     = target_ < lane_ ? -1 : target_ > lane_ ? 1 : 0;
        return e;
    }

private:
    bool occupies(const ObjectData& o, int lane) const {
        return (o.lane == lane || o.target_lane == lane) && o.lane >= 0;
    }

    bool slowAhead(const ObjectList& objects, int lane, float32 within) const {
        for (size_t i = 0; i < objects.count; ++i) {
            const auto& o = objects.objects[i];
            if (occupies(o, lane) && o.s > s_ && o.s < s_ + within && o.speed < 0.85f * cruise_) return true;
        }
        return false;
    }

    int nextLane(const ObjectList& objects) {
        if (script_ == Script::WEAVE)            return lane_ + (++attempts_ % 2 ? 1 : -1);
        if (slowAhead(objects, lane_, 90.0f))    return lane_ - 1;
        if (lane_ < kEgoDefaultLane && !slowAhead(objects, lane_ + 1, 130.0f)) return lane_ + 1;
        return lane_;
    }

    void changeLanes(const ObjectList& objects, const RoadFeatures& road) {
        if (target_ != lane_) {
            if (signal_time_ <= 0.0f) return;
            signal_time_ -= kDt;
            if (signal_time_ <= 0.0f && !free(objects, road, target_)) target_ = lane_;
            return;
        }
        if (time_ < next_change_) return;
        next_change_ = time_ + 0.5f;
        const int target = nextLane(objects);
        if (target == lane_ || target < 0 || target >= kNumLanes || !free(objects, road, target)) return;
        target_      = target;
        progress_    = 0.0f;
        signal_time_ = 1.0f;
        next_change_ = time_ + (script_ == Script::WEAVE ? 8.0f : 5.5f);
    }

    bool free(const ObjectList& objects, const RoadFeatures& road, int lane) const {
        if (v_ < 4.0f) return false;
        const float32 front = s_ + 0.5f * kEgoLength;
        for (size_t i = 0; i < objects.count; ++i) {
            const auto& o = objects.objects[i];
            if (!occupies(o, lane)) continue;
            const float32 ahead  = o.s - 0.5f * o.length - front;
            const float32 behind = s_ - 0.5f * kEgoLength - o.s - 0.5f * o.length;
            if (o.s > s_ ? ahead  < 4.0f + 0.6f * v_      + 2.0f * std::max(0.0f, v_ - o.speed)
                         : behind < 4.0f + 0.6f * o.speed + 2.0f * std::max(0.0f, o.speed - v_)) return false;
        }
        for (size_t i = 0; i < road.intersection_count; ++i)
            if (road.intersections[i].stop_line_s > s_ - 25.0f && road.intersections[i].stop_line_s < s_ + 80.0f) return false;
        for (size_t i = 0; i < road.crosswalk_count; ++i)
            if (road.crosswalks[i].s > s_ - 5.0f && road.crosswalks[i].s < s_ + 80.0f) return false;
        return true;
    }

    float32 wantedAccel(const ObjectList& objects, const RoadFeatures& road) const {
        if (script_ == Script::STAND) return -4.0f;
        const float32 phase = std::fmod(time_, 20.0f);
        if (script_ == Script::HARD_BRAKE && phase > 11.0f && phase < 17.0f) return -9.0f;

        const float32 front = s_ + 0.5f * kEgoLength;
        float32 a = 1.5f * (1.0f - std::pow(v_ / std::max(cruise_, 1.0f), 4.0f));
        const auto keepDistance = [&](float32 gap, float32 lead) {
            gap = std::max(gap, 0.2f);
            const float32 wish = 3.0f + std::max(0.0f, v_ * 1.5f + v_ * (v_ - lead) / 3.9f);
            const float32 safe = (std::sqrt(0.0225f + lead * lead + 18.0f * std::max(gap - 1.0f, 0.0f)) - 0.15f - v_) / kDt;
            a = std::min({ a, 1.5f * (1.0f - (wish / gap) * (wish / gap)), safe });
        };
        for (size_t i = 0; i < objects.count; ++i) {
            const auto& o = objects.objects[i];
            if (o.s > s_ && (occupies(o, lane_) || occupies(o, target_))) keepDistance(o.s - 0.5f * o.length - front, o.speed);
        }
        for (size_t i = 0; i < road.intersection_count; ++i) {
            const auto&   x        = road.intersections[i];
            const float32 distance = x.stop_line_s - front;
            if (distance <= 0.0f || x.state == TrafficLightState::GREEN) continue;
            if (x.state == TrafficLightState::RED || v_ * v_ / (2.0f * distance) < 3.0f) keepDistance(distance + 1.5f, 0.0f);
        }
        for (size_t i = 0; i < road.crosswalk_count; ++i) {
            const float32 distance = road.crosswalks[i].s - 5.0f - front;
            if (road.crosswalks[i].occupied && distance > -2.5f) keepDistance(std::max(distance, 0.0f) + 2.5f, 0.0f);
        }
        return std::clamp(a, -9.0f, 1.5f);
    }

    Script  script_;
    float32 s_ = 0.0f, d_ = laneCenter(kEgoDefaultLane);
    float32 v_ = 0.0f, a_ = 0.0f, v_lat_ = 0.0f;
    float32 cruise_ = 0.0f, time_ = 0.0f;
    int     lane_ = kEgoDefaultLane, target_ = kEgoDefaultLane, attempts_ = 0;
    float32 progress_ = 0.0f, signal_time_ = 0.0f, next_change_ = 4.0f;
};

// ─── Test bench ────────────────────────────────────────────────────────────

/// ScenarioSWC → scripted ego → EnvironmentModelSWC, in the order of the real system.
class Bench {
public:
    Bench(int scenario, uint32 seed, Script script = Script::CRUISE) : ego_(script) {
        env_.port_scenario_config.connect(config_port_.slot());
        env_.port_ego_state.connect(ego_port_.slot());
        config_.connect(config_port_.slot());
        catalogue_.connect(scenario_.port_scenario_config.slot());
        ego_state_.connect(ego_port_.slot());
        objects_.connect(env_.port_object_list.slot());
        features_.connect(env_.port_road_features.slot());
        scenario_.init();
        scenario_.setAutoCycle(false);
        scenario_.configure();
        env_.init();
        env_.configure();
        start(scenario, seed);
    }

    /// Starts a new run whose ScenarioConfig::seed is exactly `seed`.
    void start(int scenario, uint32 seed) {
        ++runs_;
        scenario_.setSeed(seed - runs_);   // configure() has already started run 1
        scenario_.setScenario(scenario);
    }

    void setDensity(int density) { density_ = density; }

    void step() {
        scenario_.step(kDt);
        ScenarioConfig cfg = catalogue_.read();
        if (density_ >= 0) cfg.traffic_density = density_;
        config_port_.write(cfg);
        if (cfg.run_id != run_id_) { run_id_ = cfg.run_id; ego_.reset(cfg); }
        else                       ego_.step(objects_.read(), features_.read());
        ego_port_.write(ego_.state(cfg));
        env_.step(kDt);
    }

    const ScenarioConfig& cfg()      const { return config_.read(); }
    const EgoState&       ego()      const { return ego_state_.read(); }
    const ObjectList&     objects()  const { return objects_.read(); }
    const RoadFeatures&   features() const { return features_.read(); }

private:
    ScenarioSWC                  scenario_;
    EnvironmentModelSWC          env_;
    ScriptedEgo                  ego_;
    SenderPort<ScenarioConfig>   config_port_;
    SenderPort<EgoState>         ego_port_;
    ReceiverPort<ScenarioConfig> catalogue_, config_;
    ReceiverPort<EgoState>       ego_state_;
    ReceiverPort<ObjectList>     objects_;
    ReceiverPort<RoadFeatures>   features_;
    uint32                       runs_    = 0;
    uint32                       run_id_  = 0;
    int                          density_ = -1;
};

// ─── Observation ───────────────────────────────────────────────────────────

struct Problem { int count = 0; std::string first; };
using Problems = std::map<std::string, Problem>;

struct Tally {
    Problems problems;
    double   speed_sum = 0.0;  long speed_samples = 0;    ///< Main-road vehicles [m/s]
    double   count_sum = 0.0;  long cycles = 0;
    size_t   max_count = 0;
    int      lane_changes = 0;
    int      greens = 0, yellows = 0, reds = 0;
    int      crossed_main_road = 0;                       ///< Side-road vehicles that got across
    int      pedestrians_across = 0;
    int      zebras_met = 0, zebras_stopped = 0;          ///< By the ego
    int      merged = 0;
    int      ramp_waits = 0;                              ///< Ramp vehicles that had to stop
    float32  hardest_braking = 0.0f;
    std::set<ObjectClass> classes;

    double meanSpeed() const { return speed_samples ? speed_sum / static_cast<double>(speed_samples) : 0.0; }
    double meanCount() const { return cycles ? count_sum / static_cast<double>(cycles) : 0.0; }
};

struct Rect { float32 s, d, ux, uy, half_length, half_width; };   ///< (ux, uy) = heading in (s, d)

Rect rectOf(const ObjectData& o) {
    return { o.s, o.d, std::cos(o.yaw), std::sin(o.yaw), 0.5f * o.length, 0.5f * o.width };
}

/// Separating-axis test for two oriented rectangles.
bool overlaps(const Rect& a, const Rect& b) {
    const float32 ds = b.s - a.s, dd = b.d - a.d;
    if (std::fabs(ds) > 13.0f || std::fabs(dd) > 13.0f) return false;
    const auto separated = [&](float32 nx, float32 ny) {
        const auto reach = [&](const Rect& r) {
            return r.half_length * std::fabs(r.ux * nx + r.uy * ny) + r.half_width * std::fabs(-r.uy * nx + r.ux * ny);
        };
        return std::fabs(ds * nx + dd * ny) > reach(a) + reach(b);
    };
    return !separated(a.ux, a.uy) && !separated(-a.uy, a.ux) && !separated(b.ux, b.uy) && !separated(-b.uy, b.ux);
}

bool isPedestrian(const ObjectData& o) { return o.class_id == ObjectClass::PEDESTRIAN; }
bool isCrossing(const ObjectData& o)   { return o.lane < 0 && !isPedestrian(o); }

/// Watches one run and notes everything that must never happen.
class Observer {
public:
    /// `flowing`: the ego gives nobody a reason to stand around for long.
    Observer(Tally& tally, std::string label, bool flowing) : t_(tally), label_(std::move(label)), flowing_(flowing) {}

    void look(const Bench& bench) {
        const auto& ego  = bench.ego();
        const auto& list = bench.objects();
        const auto& road = bench.features();
        now_ = bench.cfg().elapsed;

        ++t_.cycles;
        t_.count_sum += static_cast<double>(list.count);
        t_.max_count  = std::max(t_.max_count, list.count);
        check(list.is_valid && list.count <= kMaxObjects, "object list invalid");

        objects(bench.cfg(), ego, list);
        lights(ego, list, road);
        crossings(ego, list, road);
        ramps(list, road);

        previous_.clear();
        for (size_t i = 0; i < list.count; ++i) previous_[list.objects[i].id] = list.objects[i];
        previous_road_ = road;
        previous_ego_  = ego;
        first_ = false;
    }

private:
    void check(bool ok, const char* what, uint32 id = 0) {
        if (ok) return;
        Problem& p = t_.problems[what];
        if (p.count++ == 0) p.first = label_ + ", t = " + std::to_string(now_) + " s, object " + std::to_string(id);
    }

    const ObjectData* before(uint32 id) const {
        const auto it = previous_.find(id);
        return it == previous_.end() ? nullptr : &it->second;
    }

    void objects(const ScenarioConfig& cfg, const EgoState& ego, const ObjectList& list) {
        const Rect me{ ego.world_y, ego.lane_x, std::cos(ego.yaw), std::sin(ego.yaw), 0.5f * kEgoLength, 0.5f * kEgoWidth };
        const float32 limit = cfg.speed_limit / 3.6f;
        std::set<uint32> ids;
        std::array<Rect, kMaxObjects> rects;

        for (size_t i = 0; i < list.count; ++i) {
            const ObjectData& o = list.objects[i];
            rects[i] = rectOf(o);
            t_.classes.insert(o.class_id);

            check(o.id != 0 && ids.insert(o.id).second, "id is zero or not unique", o.id);
            check(std::isfinite(o.s + o.d + o.speed + o.lateral_speed + o.accel + o.yaw), "NaN or infinity", o.id);
            check(o.y >= -80.01f && o.y <= 260.01f, "object outside the documented range", o.id);
            check(std::fabs(o.y - (o.s - ego.world_y)) < 1e-3f && std::fabs(o.x - (o.d - ego.lane_x)) < 1e-3f,
                  "relative position inconsistent", o.id);

            if (overlaps(me, rects[i])) check(false, o.s < ego.world_y ? "traffic drove into the ego" : "ego touched an object", o.id);
            for (size_t j = 0; j < i; ++j) {
                if (overlaps(rects[i], rects[j])) check(false, "objects overlap", o.id);
            }

            if (!isPedestrian(o)) {
                check(o.accel >= -9.01f && o.accel <= 3.0f, "vehicle acceleration out of bounds", o.id);
                check(o.speed >= 0.0f && o.speed <= 1.2f * limit + 0.1f, "vehicle speed out of bounds", o.id);
                t_.hardest_braking = std::max(t_.hardest_braking, -o.accel);
            }
            if (o.lane >= 0) {
                t_.speed_sum += o.speed;
                ++t_.speed_samples;
                check(o.lane <= kRampLane && o.target_lane >= 0 && o.target_lane <= kRampLane, "impossible lane", o.id);
                if (o.class_id == ObjectClass::TRUCK || o.class_id == ObjectClass::BUS)
                    check(o.lane >= 2 && o.target_lane >= 2, "heavy vehicle in a left-hand lane", o.id);
                if (o.lane == o.target_lane && o.lane != kRampLane)
                    check(std::fabs(o.d - laneCenter(o.lane)) < 0.2f, "vehicle beside its lane", o.id);
                if (o.lane != o.target_lane) check(o.indicator != 0, "lane change without indicator", o.id);
            }

            if (const ObjectData* p = before(o.id)) {
                check(std::fabs((o.s - p->s) / kDt - o.speed) < 0.05f, "speed is not ds/dt", o.id);
                check(std::fabs((o.d - p->d) / kDt - o.lateral_speed) < 0.05f, "lateral_speed is not dd/dt", o.id);
                check(std::fabs((o.speed - p->speed) / kDt - o.accel) < 0.05f || isPedestrian(o), "accel is not dv/dt", o.id);
                check(o.variant == p->variant && o.class_id == p->class_id && o.length == p->length, "object changed its identity", o.id);
                if (p->lane != p->target_lane && o.lane == o.target_lane && o.lane != p->lane) ++t_.lane_changes;
            } else if (!first_ && o.y > -70.0f && o.y < 215.0f) {
                // Side roads and ramps begin beside the main road, a ramp far ahead of the ego
                const bool aside = isPedestrian(o)       ? std::fabs(o.d) > 8.0f
                                 : o.lane == kRampLane   ? o.d > 85.0f && o.y > 95.0f
                                 : o.lane < 0            && std::fabs(o.d) > 25.0f;
                check(aside, "vehicle popped up in view", o.id);
            }

            if (o.lane >= 0 && o.lane < kNumLanes) {
                float32& standing = standing_[o.id];
                standing = o.speed < 0.1f ? standing + kDt : 0.0f;
                check(!flowing_ || standing < 40.0f, "vehicle never drives on", o.id);
            }
        }
        for (const auto& entry : previous_) {
            const ObjectData& p = entry.second;
            const bool aside = isPedestrian(p) ? std::fabs(p.d) > 8.0f : p.lane < 0 && std::fabs(p.d) > 25.0f;
            if (ids.count(p.id) || aside) continue;
            check(p.y < -70.0f || p.y > 250.0f, "object vanished in view", p.id);
        }
    }

    void lights(const EgoState& ego, const ObjectList& list, const RoadFeatures& road) {
        for (size_t i = 0; i < road.intersection_count; ++i) {
            const Intersection& x = road.intersections[i];
            const Intersection* p = nullptr;
            for (size_t k = 0; k < previous_road_.intersection_count; ++k) {
                if (previous_road_.intersections[k].stop_line_s == x.stop_line_s) p = &previous_road_.intersections[k];
            }
            if (!first_ && p) {
                if (x.state == p->state) {
                    check(std::fabs(p->time_to_change - x.time_to_change - kDt) < 0.002f, "time_to_change does not count down");
                } else {
                    check(p->time_to_change < 0.03f, "light changed before time_to_change ran out");
                    const bool legal = (p->state == TrafficLightState::GREEN  && x.state == TrafficLightState::YELLOW) ||
                                       (p->state == TrafficLightState::YELLOW && x.state == TrafficLightState::RED)    ||
                                       (p->state == TrafficLightState::RED    && x.state == TrafficLightState::GREEN);
                    check(legal, "illegal signal sequence");
                    if (x.state == TrafficLightState::GREEN)  ++t_.greens;
                    if (x.state == TrafficLightState::YELLOW) { ++t_.yellows; check(std::fabs(x.time_to_change - 3.0f) < 0.03f, "yellow is not 3 s"); }
                    if (x.state == TrafficLightState::RED)    ++t_.reds;
                }
            }
            for (size_t k = 0; k < list.count; ++k) {
                const ObjectData& o = list.objects[k];
                const ObjectData* q = before(o.id);
                if (o.lane >= 0 && q && x.state == TrafficLightState::RED) {
                    const float32 half = 0.5f * o.length;
                    check(!(q->s + half <= x.stop_line_s && o.s + half > x.stop_line_s), "vehicle ran a red light", o.id);
                }
                if (isCrossing(o) && std::fabs(o.s - x.stop_line_s - 13.0f) < 7.0f) {
                    if (x.state != TrafficLightState::RED)
                        check(std::fabs(o.d) - 0.5f * o.length > 9.0f, "crossing traffic on the main road without red", o.id);
                    if (q && std::fabs(o.d) > 15.0f && std::fabs(q->d) <= 15.0f && o.d * o.lateral_speed > 0.0f) ++t_.crossed_main_road;
                }
            }
            // The ego obeys, so a light it cannot stop for would show here.
            const float32 front = ego.world_y + 0.5f * kEgoLength, was = previous_ego_.world_y + 0.5f * kEgoLength;
            if (!first_ && x.state == TrafficLightState::RED) check(!(was <= x.stop_line_s && front > x.stop_line_s), "ego was forced over a red light");
        }
    }

    void crossings(const EgoState& ego, const ObjectList& list, const RoadFeatures& road) {
        for (size_t i = 0; i < road.crosswalk_count; ++i) {
            const Crosswalk& c = road.crosswalks[i];
            bool on_road = false, near = false;
            for (size_t k = 0; k < list.count; ++k) {
                const ObjectData& o = list.objects[k];
                if (!isPedestrian(o) || std::fabs(o.s - c.s) > 2.5f) continue;
                on_road |= std::fabs(o.d) < kRoadHalfWidth + 0.25f;
                near    |= std::fabs(o.d) < 8.5f;
                const ObjectData* q = before(o.id);
                if (q && std::fabs(o.d) >= 7.5f && std::fabs(q->d) < 7.5f) {
                    ++t_.pedestrians_across;
                    check(entered_.count(o.id) && entered_[o.id] * o.d < 0.0f, "pedestrian turned round on the road", o.id);
                }
                if (q && std::fabs(o.d) < 7.5f && std::fabs(q->d) >= 7.5f) entered_[o.id] = o.d;
            }
            if (c.s > ego.world_y - 75.0f && c.s < ego.world_y + 255.0f) {
                check(c.occupied || !on_road, "pedestrian on the road, crossing not marked occupied");
                check(!c.occupied || near,    "crossing marked occupied without anybody there");
            }
            const float32 front = ego.world_y + 0.5f * kEgoLength;
            if (ego.speed_kph < 5.0f && c.occupied && c.s > front && c.s - front < 20.0f) stopped_at_ = c.s;
            if (!first_ && front > c.s && previous_ego_.world_y + 0.5f * kEgoLength <= c.s) {
                ++t_.zebras_met;
                if (stopped_at_ == c.s) ++t_.zebras_stopped;
                check(!c.occupied, "ego drove over an occupied crossing");
            }
        }
        for (size_t k = 0; k < list.count; ++k) {
            const ObjectData& o = list.objects[k];
            if (isPedestrian(o) && std::fabs(o.d) < kRoadHalfWidth) {
                bool on_zebra = false;
                for (size_t i = 0; i < road.crosswalk_count; ++i) on_zebra |= std::fabs(o.s - road.crosswalks[i].s) < 2.0f;
                check(on_zebra, "pedestrian on the road away from a crossing", o.id);
            }
        }
    }

    void ramps(const ObjectList& list, const RoadFeatures& road) {
        for (size_t k = 0; k < list.count; ++k) {
            const ObjectData& o = list.objects[k];
            const ObjectData* q = before(o.id);
            if (o.lane == kRampLane) {
                bool on_ramp = false;
                for (size_t i = 0; i < road.ramp_count; ++i) {
                    on_ramp |= o.s > road.ramps[i].start_s - kRampReach - 5.0f && o.s + 0.5f * o.length < road.ramps[i].end_s;
                }
                check(on_ramp, "vehicle beyond the end of the acceleration lane", o.id);
                if (q && o.speed < 0.3f && q->speed >= 0.3f) ++t_.ramp_waits;
            }
            if (q && q->lane == kRampLane && o.lane != kRampLane) {
                check(o.lane == kNumLanes - 1, "ramp vehicle ended up in the wrong lane", o.id);
                ++t_.merged;
            }
        }
    }

    Tally&                       t_;
    std::string                  label_;
    std::map<uint32, ObjectData> previous_;
    std::map<uint32, float32>    entered_;        ///< Pedestrian → side of the road it came from
    std::map<uint32, float32>    standing_;       ///< Main-road vehicle → time since it stopped [s]
    RoadFeatures                 previous_road_;
    EgoState                     previous_ego_;
    float32                      stopped_at_ = -1e9f;
    float32                      now_        = 0.0f;
    bool                         first_      = true;
    bool                         flowing_;
};

const char* const kScenarioNames[] = { "Highway cruise", "City driving", "Emergency brake", "Lane change",
                                       "Traffic jam", "Pedestrian crossing", "Intersection", "Highway merge" };
constexpr int kScenarios = 8;

void run(int scenario, uint32 seed, Script script, float32 seconds, Tally& tally) {
    Bench    bench(scenario, seed, script);
    Observer observer(tally, std::string(kScenarioNames[scenario]) + ", seed " + std::to_string(seed) + ", " +
                             kScriptNames[static_cast<int>(script)], script == Script::CRUISE);
    const int cycles = static_cast<int>(seconds / kDt);
    for (int i = 0; i < cycles; ++i) {
        bench.step();
        observer.look(bench);
    }
}

// ─── Driver model ──────────────────────────────────────────────────────────

void test_car_following() {
    TEST("Car following: finite, bounded, settles at the desired headway");
    traffic::Driver driver;
    for (const float32 gap : { -20.0f, -1.0f, 0.0f, 0.05f }) {
        ASSERT_TRUE(traffic::followAccel(20.0f, 30.0f, gap, 20.0f, driver) == -traffic::kMaxBrake);
    }
    for (float32 v = 0.0f; v < 45.0f; v += 1.7f) {
        for (float32 lead = 0.0f; lead < 45.0f; lead += 2.3f) {
            for (float32 gap = 0.0f; gap < 300.0f; gap += 3.1f) {
                const float32 a = traffic::followAccel(v, 30.0f, gap, lead, driver);
                ASSERT_TRUE(a >= -traffic::kMaxBrake && a <= driver.max_accel);
            }
        }
    }
    float32 v = 28.0f, gap = 80.0f;
    for (int i = 0; i < 60 * 120; ++i) {
        v   = std::max(0.0f, v + kDt * traffic::followAccel(v, 30.0f, gap, 20.0f, driver));
        gap += (20.0f - v) * kDt;
    }
    ASSERT_LE(std::fabs(v - 20.0f), 0.05f);
    ASSERT_LE(std::fabs(gap - (driver.min_gap + 20.0f * driver.headway)), 0.5f);
    PASS();
}

void test_safe_speed() {
    TEST("Safe speed: a follower that respects it never touches a braking leader");
    float32 closest = 1e9f;
    for (float32 lead0 = 0.0f; lead0 < 40.0f; lead0 += 1.3f) {
        for (float32 gap0 = 0.7f; gap0 < 60.0f; gap0 += 1.9f) {
            // Start at the very limit, then the leader slams on the brakes.
            float32 lead = lead0, gap = gap0, v = lead0;
            v = std::max(0.0f, v + kDt * traffic::safeAccel(v, gap, lead, kDt));
            for (int i = 0; i < 60 * 8; ++i) {
                const float32 a = std::max(-traffic::kMaxBrake, traffic::safeAccel(v, gap, lead, kDt));
                lead = std::max(0.0f, lead - traffic::kMaxBrake * kDt);
                v    = std::max(0.0f, v + std::min(a, 2.0f) * kDt);
                gap += (lead - v) * kDt;
                closest = std::min(closest, gap);
            }
        }
    }
    ASSERT_GE(closest, 0.0f);
    PASS();
}

// ─── What must hold in every scenario ──────────────────────────────────────

void test_scenario(int scenario) {
    TEST(std::string("Traffic is safe and consistent: ") + kScenarioNames[scenario]);
    Tally cruise, all;
    for (int k = 1; k <= seeds; ++k) {
        for (const Script script : kScripts) {
            run(scenario, static_cast<uint32>(k * 37), script, 60.0f, script == Script::CRUISE ? cruise : all);
        }
    }
    if (verbose) {
        const Tally& t = cruise;
        std::printf("\n         objects %.1f (max %zu), mean %.0f km/h, hardest braking %.1f, lane changes %d, lights G%d Y%d R%d, "
                    "side road %d, people %d, zebras %d/%d, merged %d (%d waited)\n         ", t.meanCount(), t.max_count, t.meanSpeed() * 3.6,
                    static_cast<double>(t.hardest_braking), t.lane_changes, t.greens, t.yellows, t.reds, t.crossed_main_road,
                    t.pedestrians_across, t.zebras_stopped, t.zebras_met, t.merged, t.ramp_waits);
        std::fflush(stdout);
    }
    ASSERT_CLEAN(cruise.problems);
    ASSERT_CLEAN(all.problems);

    // Something has to happen, or the checks above prove nothing.
    ASSERT_GE(cruise.meanCount(), 8.0);
    ASSERT_GE(cruise.lane_changes + all.lane_changes, seeds);
    ASSERT_TRUE(cruise.classes.count(ObjectClass::CAR) && all.classes.count(ObjectClass::TRUCK) &&
                all.classes.count(ObjectClass::BUS) && all.classes.count(ObjectClass::BIKE));
    const auto type = static_cast<ScenarioType>(scenario);
    const bool signalled = type == ScenarioType::CITY_DRIVING || type == ScenarioType::INTERSECTION;
    ASSERT_TRUE(signalled == (cruise.greens > 0 && cruise.yellows > 0 && cruise.reds > 0));
    if (signalled) ASSERT_GE(cruise.crossed_main_road, 2 * seeds);
    if (type == ScenarioType::PEDESTRIAN_CROSSING) {
        ASSERT_GE(cruise.pedestrians_across, 2 * seeds);
        ASSERT_GE(cruise.zebras_met, seeds);
        ASSERT_GE(cruise.zebras_stopped, 0.7 * cruise.zebras_met);
    }
    if (type == ScenarioType::HIGHWAY_MERGE) ASSERT_GE(cruise.merged, 4 * seeds);
    if (type == ScenarioType::TRAFFIC_JAM) {
        ASSERT_LE(cruise.meanSpeed() * 3.6, 15.0);
        ASSERT_GE(cruise.meanSpeed() * 3.6, 3.0);
        ASSERT_GE(cruise.meanCount(), 50.0);
    }
    PASS();
}

// ─── What each scenario promises ───────────────────────────────────────────

const ObjectData* leadOf(const Bench& bench) {
    const auto&       ego  = bench.ego();
    const auto&       list = bench.objects();
    const int         lane = nearestLane(ego.lane_x);
    const ObjectData* lead = nullptr;
    for (size_t i = 0; i < list.count; ++i) {
        const auto& o = list.objects[i];
        if (o.lane == lane && o.s > ego.world_y && (!lead || o.s < lead->s)) lead = &o;
    }
    return lead;
}

const ObjectData* objectWithId(const Bench& bench, uint32 id) {
    const auto& list = bench.objects();
    for (size_t i = 0; i < list.count; ++i) if (list.objects[i].id == id) return &list.objects[i];
    return nullptr;
}

void test_start_gaps() {
    TEST("Runs start with safe gaps around the ego");
    for (int sc = 0; sc < kScenarios; ++sc) {
        for (int k = 1; k <= 3 * seeds; ++k) {
            Bench bench(sc, static_cast<uint32>(k));
            bench.step();
            const float32 v = bench.ego().speed_kph / 3.6f;
            for (size_t i = 0; i < bench.objects().count; ++i) {
                const auto& o = bench.objects().objects[i];
                if (o.lane != kEgoDefaultLane) continue;
                const float32 gap     = std::fabs(o.y) - 0.5f * (o.length + kEgoLength);
                const float32 closing = o.y > 0.0f ? v - o.speed : o.speed - v;
                ASSERT_GE(gap, 2.0f + 1.0f * std::min(v, o.speed) + 1.5f * std::max(0.0f, closing));
            }
        }
    }
    PASS();
}

void test_emergency_brake() {
    TEST("Emergency brake: the lead car stops hard in the ego's lane, no way around it");
    for (const Script script : { Script::CRUISE, Script::WEAVE }) {
        for (int k = 1; k <= seeds; ++k) {
            Bench bench(static_cast<int>(ScenarioType::EMERGENCY_BRAKE), static_cast<uint32>(k * 11), script);
            uint32  braking = 0;
            int     events = 0, stops = 0;
            float32 first_at = 0.0f, stood = 0.0f;
            for (int i = 0; i < static_cast<int>(70.0f / kDt); ++i) {
                bench.step();
                const float32     v    = bench.ego().speed_kph / 3.6f;
                const ObjectData* lead = leadOf(bench);
                if (i == 0) {
                    ASSERT_TRUE(lead != nullptr);
                    const float32 headway = (lead->y - 0.5f * (lead->length + kEgoLength)) / v;
                    ASSERT_GE(headway, 1.6f);
                    ASSERT_LE(headway, 2.0f);
                }
                if (!braking && lead && lead->accel < -7.5f && lead->speed > 5.0f) {
                    braking = lead->id;
                    if (++events == 1) first_at = bench.cfg().elapsed;
                    ASSERT_GE((lead->y - 0.5f * (lead->length + kEgoLength)) / v, 1.0f);
                    if (events == 1 && script == Script::CRUISE) {
                        for (const int side : { kEgoDefaultLane - 1, kEgoDefaultLane + 1 }) {
                            bool blocked = false;
                            for (size_t n = 0; n < bench.objects().count; ++n) {
                                const auto& o = bench.objects().objects[n];
                                blocked |= o.lane == side && std::fabs(o.y) < 0.5f * (o.length + kEgoLength);
                            }
                            ASSERT_TRUE(blocked);
                        }
                    }
                } else if (braking) {
                    const ObjectData* o = objectWithId(bench, braking);
                    ASSERT_TRUE(o != nullptr);
                    if (o->speed == 0.0f) stood += kDt;
                    if (stood > 0.0f && o->speed > 0.0f) {
                        ASSERT_GE(stood, 3.5f);
                        ASSERT_LE(stood, 5.0f);
                        ++stops;
                        braking = 0;
                        stood   = 0.0f;
                    }
                }
            }
            if (script == Script::CRUISE) {
                ASSERT_GE(first_at, 5.5f);
                ASSERT_LE(first_at, 7.0f);
                ASSERT_GE(events, 2);
            }
            ASSERT_GE(stops, 1);
        }
    }
    PASS();
}

void test_slow_truck() {
    TEST("Lane change: slow truck ahead in the ego's lane, the lane next to it free");
    int overtaken = 0, soon = 0;
    for (int k = 1; k <= 2 * seeds; ++k) {
        Bench bench(static_cast<int>(ScenarioType::LANE_CHANGE), static_cast<uint32>(k * 13), Script::OVERTAKE);
        bench.step();
        const float32     limit = bench.cfg().speed_limit;
        const ObjectData* truck = leadOf(bench);
        ASSERT_TRUE(truck && truck->class_id == ObjectClass::TRUCK);
        ASSERT_GE(truck->y, 105.0f);
        ASSERT_LE(truck->y, 135.0f);
        ASSERT_GE(truck->speed * 3.6f, 0.54f * limit);
        ASSERT_LE(truck->speed * 3.6f, 0.61f * limit);
        for (size_t i = 0; i < bench.objects().count; ++i) {
            const auto& o = bench.objects().objects[i];
            ASSERT_TRUE(o.lane != kEgoDefaultLane - 1 || o.y < -50.0f || o.y > 190.0f);
        }

        // Whoever has overtaken it meets the next slow vehicle, usually soon. Those who
        // keep changing lanes afterwards may have to wait longer.
        const uint32 first  = truck->id;
        float32      passed = -1.0f, next = -1.0f;
        for (int i = 0; i < static_cast<int>(90.0f / kDt) && next < 0.0f; ++i) {
            bench.step();
            const float32 now = static_cast<float32>(i) * kDt;
            for (size_t n = 0; n < bench.objects().count; ++n) {
                const auto& o = bench.objects().objects[n];
                if (o.id == first) {
                    if (passed < 0.0f && o.y < -12.0f) passed = now;
                } else if (passed >= 0.0f && o.lane == nearestLane(bench.ego().lane_x) && o.y > 60.0f &&
                           o.speed * 3.6f > 0.54f * limit && o.speed * 3.6f < 0.62f * limit) {
                    next = now;
                }
            }
        }
        if (passed < 0.0f || passed > 40.0f) continue;
        ++overtaken;
        ASSERT_GE(next, 0.0f);
        ASSERT_LE(next - passed, 48.0f);
        soon += next - passed < 25.0f ? 1 : 0;
    }
    ASSERT_GE(overtaken, seeds);
    ASSERT_GE(soon, 0.7f * static_cast<float32>(overtaken));
    PASS();
}

void test_jam_fills_all_lanes() {
    TEST("Traffic jam: starts with queues in all lanes, ahead of the ego and behind it");
    for (int k = 1; k <= 10 * seeds; ++k) {
        Bench bench(static_cast<int>(ScenarioType::TRAFFIC_JAM), static_cast<uint32>(k));
        bench.step();
        int ahead[kNumLanes] = {}, behind[kNumLanes] = {};
        for (size_t i = 0; i < bench.objects().count; ++i) {
            const auto& o = bench.objects().objects[i];
            if (o.lane < 0 || o.lane >= kNumLanes) continue;
            ahead[o.lane]  += o.y > 0.0f && o.y - 0.5f * o.length < 40.0f;     // gap to its rear end
            behind[o.lane] += o.y < 0.0f;
        }
        for (int lane = 0; lane < kNumLanes; ++lane) {
            ASSERT_GE(ahead[lane], 1);
            ASSERT_GE(behind[lane], 1);
        }
    }
    PASS();
}

void test_stop_and_go() {
    TEST("Traffic jam: vehicles stop and go in turns");
    for (int k = 1; k <= seeds; ++k) {
        Bench bench(static_cast<int>(ScenarioType::TRAFFIC_JAM), static_cast<uint32>(k * 17));
        std::map<uint32, std::pair<float32, float32>> range;   // id → slowest, fastest
        std::map<uint32, float32> seen;
        for (int i = 0; i < static_cast<int>(40.0f / kDt); ++i) {
            bench.step();
            for (size_t n = 0; n < bench.objects().count; ++n) {
                const auto& o = bench.objects().objects[n];
                auto& r = range.emplace(o.id, std::make_pair(o.speed, o.speed)).first->second;
                r.first  = std::min(r.first, o.speed);
                r.second = std::max(r.second, o.speed);
                seen[o.id] += kDt;
            }
        }
        int watched = 0, both = 0;
        for (const auto& r : range) {
            if (seen[r.first] < 35.0f) continue;
            ++watched;
            if (r.second.first < 0.5f && r.second.second > 3.5f) ++both;
        }
        ASSERT_GE(watched, 30);
        ASSERT_GE(both, 0.8 * watched);
    }
    PASS();
}

void test_first_light() {
    TEST("Intersection: the first light stops the ego, comfortably and predictably");
    for (int k = 1; k <= 2 * seeds; ++k) {
        Bench bench(static_cast<int>(ScenarioType::INTERSECTION), static_cast<uint32>(k * 19));
        TrafficLightState last = TrafficLightState::GREEN;
        float32 red_at = 0.0f, line = 0.0f;
        int     crossed = 0;
        bool    stopped = false, over = false;
        for (int i = 0; i < static_cast<int>(40.0f / kDt) && !over; ++i) {
            bench.step();
            const auto& x = bench.features().intersections[0];
            if (i == 0) line = x.stop_line_s;
            ASSERT_TRUE(x.stop_line_s == line);
            const float32 v        = bench.ego().speed_kph / 3.6f;
            const float32 distance = line - bench.ego().world_y - 0.5f * kEgoLength;
            if (x.state != last) {
                if (x.state == TrafficLightState::YELLOW) { ASSERT_GE(distance, 45.0f); ASSERT_LE(distance, 70.0f); }
                if (x.state == TrafficLightState::RED)    red_at = bench.cfg().elapsed;
                if (x.state == TrafficLightState::GREEN) {
                    ASSERT_GE(bench.cfg().elapsed - red_at, 7.9f);
                    ASSERT_LE(bench.cfg().elapsed - red_at, 10.1f);
                    over = true;
                }
                last = x.state;
            }
            stopped |= x.state == TrafficLightState::RED && v < 0.3f && distance > 0.0f && distance < 40.0f;
            for (size_t n = 0; n < bench.objects().count; ++n) {
                const auto& o = bench.objects().objects[n];
                crossed += isCrossing(o) && std::fabs(o.d) < 0.1f && std::fabs(o.s - line - 13.0f) < 7.0f;
            }
        }
        ASSERT_TRUE(stopped && over);
        ASSERT_GE(crossed, 1);
    }
    PASS();
}

void test_installations() {
    TEST("Signs, junctions, crossings and ramps are where they should be");
    for (int sc = 0; sc < kScenarios; ++sc) {
        Bench bench(sc, 5);
        std::map<float32, int> signs;
        std::set<float32> junctions, crosswalks;
        std::map<float32, float32> ramps;
        for (int i = 0; i < static_cast<int>(60.0f / kDt); ++i) {
            bench.step();
            const auto& f = bench.features();
            for (size_t n = 0; n < f.sign_count; ++n)         signs[f.signs[n].s] = f.signs[n].value_kph;
            for (size_t n = 0; n < f.intersection_count; ++n) junctions.insert(f.intersections[n].stop_line_s);
            for (size_t n = 0; n < f.crosswalk_count; ++n)    crosswalks.insert(f.crosswalks[n].s);
            for (size_t n = 0; n < f.ramp_count; ++n)         ramps[f.ramps[n].start_s] = f.ramps[n].end_s;
        }
        const auto& cfg = bench.cfg();
        ASSERT_TRUE(!signs.empty() && signs.begin()->first >= 20.0f && signs.begin()->first <= 55.0f);
        for (const auto& s : signs) ASSERT_TRUE(s.second == static_cast<int>(cfg.speed_limit));

        const auto spaced = [](const std::set<float32>& at, float32 lo, float32 hi) {
            for (auto a = at.begin(), b = std::next(a); b != at.end(); ++a, ++b) if (*b - *a < lo || *b - *a > hi) return false;
            return true;
        };
        ASSERT_TRUE(junctions.empty() == !cfg.has_intersection);
        ASSERT_TRUE(crosswalks.empty() == (cfg.type != ScenarioType::PEDESTRIAN_CROSSING));
        ASSERT_TRUE(ramps.empty() == (cfg.type != ScenarioType::HIGHWAY_MERGE));
        if (!junctions.empty())  ASSERT_TRUE(spaced(junctions, 219.0f, 281.0f));
        if (!crosswalks.empty()) ASSERT_TRUE(spaced(crosswalks, 159.0f, 201.0f) && std::fabs(*crosswalks.begin() - 95.0f) < 5.0f);
        std::set<float32> starts;
        for (const auto& ramp : ramps) {
            starts.insert(ramp.first);
            ASSERT_TRUE(ramp.second - ramp.first >= 219.0f && ramp.second - ramp.first <= 251.0f);
        }
        if (!starts.empty()) ASSERT_TRUE(spaced(starts, 449.0f, 501.0f) && std::fabs(*starts.begin() - 60.0f) < 5.0f);
        for (const auto& s : signs) {
            for (const float32 j : junctions) ASSERT_TRUE(s.first < j || s.first > j + 20.0f);
            for (const auto& ramp : ramps)    ASSERT_TRUE(s.first < ramp.first || s.first > ramp.second);
        }
    }
    PASS();
}

void test_density() {
    TEST("Traffic density setting has an effect, 0 means empty roads");
    const auto count = [](int density) {
        Bench bench(static_cast<int>(ScenarioType::HIGHWAY_CRUISE), 3);
        bench.setDensity(density);
        double sum = 0.0;
        for (int i = 0; i < 600; ++i) { bench.step(); sum += static_cast<double>(bench.objects().count); }
        return sum / 600.0;
    };
    const double none = count(0), light = count(2), normal = count(5), heavy = count(10);
    ASSERT_LE(none, 0.0);
    ASSERT_GE(light, 4.0);
    ASSERT_GE(normal, light + 2.0);
    ASSERT_GE(heavy, normal + 5.0);
    PASS();
}

void test_zebra_for_hours() {
    TEST("Pedestrian crossing: people keep crossing and traffic keeps moving, also after an hour");
    for (const uint32 seed : { 1u, 8u }) {
        Bench   bench(static_cast<int>(ScenarioType::PEDESTRIAN_CROSSING), seed);
        float32 standing = 0.0f, longest = 0.0f;
        for (int i = 0; i < static_cast<int>(5400.0f / kDt); ++i) {
            bench.step();
            standing = bench.ego().speed_kph < 0.5f ? standing + kDt : 0.0f;
            longest  = std::max(longest, standing);
        }
        ASSERT_LE(longest, 60.0f);
    }
    PASS();
}

void test_auto_cycle_after_hold() {
    TEST("Auto-cycle switched on after a long hold leaves time to watch, then moves on");
    ScenarioSWC scenario;
    ReceiverPort<ScenarioConfig> config;
    config.connect(scenario.port_scenario_config.slot());
    scenario.init();
    scenario.setAutoCycle(false);
    scenario.configure();
    scenario.setScenario(2);
    const auto run = [&scenario](float32 seconds) {
        for (int i = 0; i < static_cast<int>(seconds / kDt); ++i) scenario.step(kDt);
    };
    run(60.0f);
    const uint32 held = config.read().run_id;
    ASSERT_TRUE(config.read().duration == 0.0f);
    scenario.setAutoCycle(true);
    run(5.0f);
    ASSERT_TRUE(config.read().run_id == held);
    ASSERT_GE(config.read().duration, config.read().elapsed);      // the display counts down to it
    run(6.0f);
    ASSERT_TRUE(config.read().run_id == held + 1);

    // Off and on again early in a scenario changes nothing
    const float32 duration = config.read().duration;
    scenario.setAutoCycle(false);
    run(1.0f);
    scenario.setAutoCycle(true);
    run(1.0f);
    ASSERT_TRUE(config.read().run_id == held + 1 && config.read().duration == duration);
    PASS();
}

// ─── Reproducibility ───────────────────────────────────────────────────────

uint64 fingerprint(Bench& bench, float32 seconds) {
    uint64 hash = 1469598103934665603ull;
    const auto mix = [&hash](const void* data, size_t size) {
        const auto* bytes = static_cast<const uint8*>(data);
        for (size_t i = 0; i < size; ++i) hash = (hash ^ bytes[i]) * 1099511628211ull;
    };
    for (int i = 0; i < static_cast<int>(seconds / kDt); ++i) {
        bench.step();
        for (size_t n = 0; n < bench.objects().count; ++n) {
            const auto&   o = bench.objects().objects[n];
            const float32 v[] = { o.s, o.d, o.speed, o.accel, o.yaw, o.lateral_speed };
            mix(&o.id, sizeof o.id);
            mix(&o.variant, sizeof o.variant);
            mix(v, sizeof v);
        }
    }
    return hash;
}

void test_determinism() {
    TEST("Equal seeds give equal runs, also after other scenarios");
    for (int sc = 0; sc < kScenarios; ++sc) {
        Bench fresh(sc, 42);
        const uint64 expected = fingerprint(fresh, 20.0f);

        Bench other(sc, 43);
        ASSERT_TRUE(fingerprint(other, 20.0f) != expected);

        Bench used((sc + 3) % kScenarios, 7);
        fingerprint(used, 12.0f);
        used.start(sc, 42);
        ASSERT_TRUE(fingerprint(used, 20.0f) == expected);
        used.start(sc, 42);                                  // the same scenario again
        ASSERT_TRUE(fingerprint(used, 20.0f) == expected);
    }
    PASS();
}

} // namespace

int main(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "-v") == 0) verbose = true;
        else                                 seeds   = std::max(1, std::atoi(argv[i]));
    }
    Logger::setGlobalLevel(LogLevel::ERROR);
    std::cout << "═══ Environment Model Tests ═══" << std::endl;

    test_car_following();
    test_safe_speed();
    for (int sc = 0; sc < kScenarios; ++sc) test_scenario(sc);
    test_start_gaps();
    test_emergency_brake();
    test_slow_truck();
    test_jam_fills_all_lanes();
    test_stop_and_go();
    test_first_light();
    test_installations();
    test_density();
    test_zebra_for_hours();
    test_auto_cycle_after_hold();
    test_determinism();

    std::cout << "\n" << tests_passed << "/" << tests_total << " tests passed." << std::endl;
    return (tests_passed == tests_total) ? 0 : 1;
}
