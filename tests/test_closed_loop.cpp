/**
 * @file test_closed_loop.cpp
 * @brief Drives the complete system (no window) through every scenario and
 *        checks what must hold on a real road.
 *
 * Usage: test_closed_loop [seeds-per-scenario] [seconds-per-run]
 */

#include "app/Simulation.hpp"
#include "world/RoadMath.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <set>
#include <string>
#include <vector>

using namespace adas;

namespace {

int failures = 0;

void expect(bool ok, const std::string& what) {
    if (ok) return;
    ++failures;
    std::printf("  FAIL  %s\n", what.c_str());
}

// ─── Geometry ──────────────────────────────────────────────────────────────

struct Box { float32 s, d, half_s, half_d; };

Box boxOf(const ObjectData& o) {
    // Exact for the only orientations that occur at speed: along and across the road.
    const float32 c = std::fabs(std::cos(o.yaw)), n = std::fabs(std::sin(o.yaw));
    return { o.s, o.d, 0.5f * (o.length * c + o.width * n), 0.5f * (o.width * c + o.length * n) };
}

bool overlaps(const Box& a, const Box& b) {
    return std::fabs(a.s - b.s) < a.half_s + b.half_s && std::fabs(a.d - b.d) < a.half_d + b.half_d;
}

// ─── One observed run ──────────────────────────────────────────────────────

struct Receivers {
    ReceiverPort<ScenarioConfig> cfg;
    ReceiverPort<EgoState>       ego;
    ReceiverPort<ObjectList>     objects;
    ReceiverPort<RoadFeatures>   features;
    ReceiverPort<Trajectory>     trajectory;
    ReceiverPort<HudState>       hud;

    bool connect(SignalBus& bus) {
        return bus.connectReceiver(signal::SCENARIO_CONFIG, cfg) &&
               bus.connectReceiver(signal::EGO_STATE, ego) &&
               bus.connectReceiver(signal::OBJECT_LIST, objects) &&
               bus.connectReceiver(signal::ROAD_FEATURES, features) &&
               bus.connectReceiver(signal::BEST_TRAJECTORY, trajectory) &&
               bus.connectReceiver(signal::HUD_STATE, hud);
    }
};

struct Metrics {
    std::set<uint32> hit_by_ego;       ///< Objects the ego touched
    std::set<std::pair<uint32, uint32>> traffic_overlaps;
    int     red_lights_run  = 0;
    int     red_light_stops = 0;
    int     yields          = 0;       ///< Came to (almost) a stop before an occupied crossing
    int     lane_changes    = 0;
    int     overtaken       = 0;       ///< Vehicles that went from ahead to behind
    int     merged          = 0;       ///< Ramp vehicles that reached the main road
    int     aeb_events      = 0;
    int     full_stops      = 0;
    float32 max_decel       = 0.0f;
    float32 max_accel       = 0.0f;
    float32 max_over_limit  = -1e9f;   ///< [km/h]
    float32 max_abs_d       = 0.0f;
    float32 longest_stop    = 0.0f;    ///< [s]
    double  speed_sum       = 0.0;
    long    cycles          = 0;
    bool    safe_stop       = false;
    bool    bad_number      = false;
    bool    path_detached   = false;   ///< Published path does not start at the vehicle
    bool    lead_mismatch   = false;   ///< HUD names a lead vehicle that does not exist
    int     short_signals   = 0;       ///< Indicator on for less than half a second
    bool    two_distances   = false;   ///< HUD text and lead panel disagree about the distance
    bool    crossing_lead   = false;   ///< HUD presents somebody on the crossing road as the vehicle ahead

    float32 averageKph() const { return cycles ? static_cast<float32>(speed_sum / static_cast<double>(cycles)) : 0.0f; }
};

/// Watches the bus; call once after every Simulation::step().
class Observer {
public:
    explicit Observer(Metrics& m) : m_(m) {}

    void look(const Receivers& r) {
        const auto& cfg = r.cfg.read();
        const auto& ego = r.ego.read();
        const auto& obj = r.objects.read();
        if (cfg.run_id != run_id_) newRun(cfg.run_id, ego);

        const float32 dt = Simulation::kStep;
        ++m_.cycles;
        m_.speed_sum += ego.speed_kph;
        m_.max_decel      = std::max(m_.max_decel, -ego.accel);
        m_.max_accel      = std::max(m_.max_accel, ego.accel);
        m_.max_over_limit = std::max(m_.max_over_limit, ego.speed_kph - cfg.speed_limit);
        m_.max_abs_d      = std::max(m_.max_abs_d, std::fabs(ego.lane_x));
        m_.safe_stop     |= ego.safe_stop;
        m_.bad_number    |= !std::isfinite(ego.world_y + ego.lane_x + ego.speed_kph + ego.accel + ego.yaw);

        watchObjects(ego, obj);
        watchLights(ego, r.features.read());
        watchCrossings(ego, r.features.read());

        // Standstill
        if (ego.speed_kph < 0.5f) {
            if (stopped_for_ == 0.0f) ++m_.full_stops;
            stopped_for_ += dt;
            m_.longest_stop = std::max(m_.longest_stop, stopped_for_);
        } else if (ego.speed_kph > 3.0f) {
            stopped_for_ = 0.0f;
        }

        // Lane changes, counted when the new lane centre is reached
        for (int l = 0; l < kNumLanes; ++l) {
            if (l != lane_ && std::fabs(ego.lane_x - laneCenter(l)) < 0.4f) { lane_ = l; ++m_.lane_changes; }
        }

        // Planner and HUD outputs
        const auto& path = r.trajectory.read();
        if (!path.valid || path.point_count < 2 ||
            std::fabs(path.points[0].x - ego.lane_x) > 0.3f || std::fabs(path.points[0].y) > 1.0f) {
            m_.path_detached = true;
        }
        for (size_t i = 0; i < path.point_count; ++i) {
            m_.bad_number |= !std::isfinite(path.points[i].x + path.points[i].y + path.points[i].v);
        }
        const bool aeb = path.maneuver == Maneuver::EMERGENCY_BRAKE;
        if (aeb && !aeb_) ++m_.aeb_events;
        aeb_ = aeb;

        // An indicator that just flashes up means nothing to anybody; an emergency may well cut it short
        if (ego.indicator != 0 && ego.indicator == indicator_) {
            indicator_for_ += dt;
        } else {
            if (indicator_ != 0 && indicator_for_ < 0.5f && !aeb) ++m_.short_signals;
            indicator_     = ego.indicator;
            indicator_for_ = 0.0f;
        }

        const auto& hud = r.hud.read();
        const ObjectData* lead = nullptr;
        for (size_t i = 0; i < obj.count; ++i) if (obj.objects[i].id == hud.lead_id) lead = &obj.objects[i];
        m_.lead_mismatch |= hud.lead_id != 0 && !lead;
        if (lead) m_.two_distances |= !distanceAgrees(hud);

        // Unless we give way to them or brake for them, which the text may take a moment to say
        const bool beside = lead && lead->lane < 0 && lead->class_id != ObjectClass::PEDESTRIAN &&
                            std::fabs(lead->d - ego.lane_x) > 5.0f && hud.headline != "Yielding to traffic" &&
                            hud.state != AdasState::AEB_WARNING && hud.state != AdasState::AEB_ACTIVE;
        beside_for_ = beside ? beside_for_ + dt : 0.0f;
        m_.crossing_lead |= beside_for_ > 1.0f;
    }

private:
    /// "42 m · 1.8 s behind car", "Next vehicle 42 m ahead": the same 42 as in the lead panel.
    static bool distanceAgrees(const HudState& hud) {
        const std::string& text = hud.detail;
        const size_t end = text.find(" m");
        if (end == std::string::npos || text.find("to stop line") != std::string::npos ||
            text.find("to crossing") != std::string::npos) return true;
        const size_t before = text.find_last_not_of("0123456789", end - 1);
        const size_t begin  = before == std::string::npos ? 0 : before + 1;
        return begin == end || text.substr(begin, end - begin) == std::to_string(hud.gap_metres);
    }

    void newRun(uint32 id, const EgoState& ego) {
        run_id_ = id;
        lane_ = nearestLane(ego.lane_x);
        ahead_.clear(); on_ramp_.clear(); front_ = -1e9f; stopped_for_ = 0.0f; aeb_ = false;
        counted_line_ = counted_crossing_ = -1e9f;
        indicator_ = 0;
        beside_for_ = 0.0f;
    }

    void watchObjects(const EgoState& ego, const ObjectList& obj) {
        const Box me{ ego.world_y, ego.lane_x, 0.5f * kEgoLength, 0.5f * kEgoWidth };
        for (size_t i = 0; i < obj.count; ++i) {
            const auto& a = obj.objects[i];
            m_.bad_number |= !std::isfinite(a.s + a.d + a.speed + a.yaw + a.lateral_speed);
            const Box box = boxOf(a);
            if (overlaps(me, box)) m_.hit_by_ego.insert(a.id);

            if (a.lane >= 0) {
                const bool ahead = a.y > 8.0f, behind = a.y < -8.0f;
                if (ahead) ahead_.insert(a.id);
                if (behind && ahead_.erase(a.id)) ++m_.overtaken;
            }
            if (a.lane == kRampLane) on_ramp_.insert(a.id);
            else if (a.lane == kNumLanes - 1 && std::fabs(a.d - laneCenter(kNumLanes - 1)) < 0.4f &&
                     on_ramp_.erase(a.id)) ++m_.merged;

            for (size_t j = i + 1; j < obj.count; ++j) {
                const auto& b = obj.objects[j];
                if (a.class_id == ObjectClass::PEDESTRIAN && b.class_id == ObjectClass::PEDESTRIAN) continue;
                if (overlaps(box, boxOf(b))) m_.traffic_overlaps.insert({ a.id, b.id });
            }
        }
    }

    void watchLights(const EgoState& ego, const RoadFeatures& f) {
        const float32 front = ego.world_y + 0.5f * kEgoLength;
        for (size_t i = 0; i < f.intersection_count; ++i) {
            const auto& x = f.intersections[i];
            if (x.state != TrafficLightState::RED) continue;
            if (front_ <= x.stop_line_s && front > x.stop_line_s && front_ > -1e8f) ++m_.red_lights_run;
            if (ego.speed_kph < 0.5f && x.stop_line_s - front > 0.0f && x.stop_line_s - front < 60.0f &&
                counted_line_ != x.stop_line_s) {
                counted_line_ = x.stop_line_s;
                ++m_.red_light_stops;
            }
        }
        front_ = front;
    }

    void watchCrossings(const EgoState& ego, const RoadFeatures& f) {
        const float32 front = ego.world_y + 0.5f * kEgoLength;
        for (size_t i = 0; i < f.crosswalk_count; ++i) {
            const auto& c = f.crosswalks[i];
            const float32 distance = c.s - 2.0f - front;
            if (c.occupied && ego.speed_kph < 5.0f && distance > 0.0f && distance < 40.0f &&
                counted_crossing_ != c.s) {
                counted_crossing_ = c.s;
                ++m_.yields;
            }
        }
    }

    Metrics& m_;
    uint32  run_id_ = 0;
    int     lane_   = kEgoDefaultLane;
    float32 front_  = -1e9f;
    float32 stopped_for_ = 0.0f;
    float32 counted_line_ = -1e9f, counted_crossing_ = -1e9f;
    bool    aeb_ = false;
    int     indicator_     = 0;
    float32 indicator_for_ = 0.0f;
    float32 beside_for_    = 0.0f;
    std::set<uint32> ahead_, on_ramp_;
};

void drive(int scenario, uint32 seed, float32 seconds, Metrics& m) {
    Simulation sim;
    sim.scenario().setSeed(seed);
    Receivers r;
    if (!sim.init() || !r.connect(sim.bus())) { expect(false, "simulation starts"); return; }
    sim.scenario().setAutoCycle(false);
    sim.scenario().setScenario(scenario);
    Observer observer(m);
    for (int i = 0; i < static_cast<int>(seconds / Simulation::kStep); ++i) {
        sim.step();
        observer.look(r);
    }
}

/// What holds in every scenario, always.
void expectSafe(const Metrics& m, const std::string& name) {
    expect(m.hit_by_ego.empty(),       name + ": the ego touched " + std::to_string(m.hit_by_ego.size()) + " object(s)");
    expect(m.traffic_overlaps.empty(), name + ": " + std::to_string(m.traffic_overlaps.size()) + " overlap(s) within traffic");
    expect(m.red_lights_run == 0,      name + ": ran " + std::to_string(m.red_lights_run) + " red light(s)");
    expect(m.max_abs_d < kRoadHalfWidth - 0.5f * kEgoWidth, name + ": left the carriageway");
    expect(m.max_over_limit < 3.0f,    name + ": exceeded the speed limit by " + std::to_string(m.max_over_limit) + " km/h");
    expect(m.max_accel <= 3.1f,        name + ": accelerated at " + std::to_string(m.max_accel) + " m/s2");
    expect(m.max_decel <= 9.1f,        name + ": braked at " + std::to_string(m.max_decel) + " m/s2");
    expect(m.longest_stop < 30.0f,     name + ": stood still for " + std::to_string(m.longest_stop) + " s");
    expect(!m.safe_stop,               name + ": control path failed its E2E check");
    expect(!m.bad_number,              name + ": NaN or infinity in a signal");
    expect(!m.path_detached,           name + ": published path does not start at the vehicle");
    expect(!m.lead_mismatch,           name + ": HUD lead vehicle is not in the object list");
    expect(!m.two_distances,           name + ": HUD shows two different distances to the lead vehicle");
    expect(!m.crossing_lead,           name + ": HUD takes crossing traffic for the vehicle ahead");
    expect(m.short_signals == 0,       name + ": indicator flashed up " + std::to_string(m.short_signals) + " time(s)");
}

} // namespace

int main(int argc, char** argv) {
    Logger::setGlobalLevel(LogLevel::ERROR);
    const int     seeds   = argc > 1 ? std::max(1, std::atoi(argv[1])) : 5;
    const float32 seconds = argc > 2 ? static_cast<float32>(std::max(1.0, std::atof(argv[2]))) : 90.0f;

    const char* const names[] = { "Highway cruise", "City driving", "Emergency brake", "Lane change",
                                  "Traffic jam", "Pedestrian crossing", "Intersection", "Highway merge" };

    std::printf("═══ Closed loop: %d run(s) of %.0f s per scenario ═══\n", seeds, static_cast<double>(seconds));
    std::printf("%-20s %5s %5s %5s %6s %6s %6s %5s %5s %5s %5s %5s %5s %5s\n", "", "hits", "ovlp", "red!",
                "decel", "accel", "km/h", "AEB", "stops", "maxst", "chg", "ovtk", "yield", "merge");

    std::vector<Metrics> all;
    for (int sc = 0; sc < 8; ++sc) {
        Metrics m;
        for (int seed = 1; seed <= seeds; ++seed) drive(sc, static_cast<uint32>(seed * 101), seconds, m);
        std::printf("%-20s %5zu %5zu %5d %6.1f %6.1f %6.1f %5d %5d %5.1f %5d %5d %5d %5d\n", names[sc],
                    m.hit_by_ego.size(), m.traffic_overlaps.size(), m.red_lights_run,
                    static_cast<double>(m.max_decel), static_cast<double>(m.max_accel),
                    static_cast<double>(m.averageKph()), m.aeb_events, m.full_stops,
                    static_cast<double>(m.longest_stop), m.lane_changes, m.overtaken,
                    std::max(m.yields, m.red_light_stops), m.merged);
        expectSafe(m, names[sc]);
        all.push_back(m);
    }

    // ─── Each scenario has to show what its name promises ──────────────
    expect(all[0].averageKph() > 95.0f,        "Highway cruise: flows at motorway speed");
    expect(all[0].aeb_events == 0,             "Highway cruise: no emergency braking");
    expect(all[1].red_light_stops >= seeds,    "City driving: stops at red lights");
    expect(all[1].averageKph() > 15.0f,        "City driving: makes progress");
    expect(all[2].aeb_events >= seeds,         "Emergency brake: AEB intervenes");
    expect(all[2].full_stops >= seeds,         "Emergency brake: comes to a standstill");
    expect(all[2].averageKph() > 25.0f,        "Emergency brake: drives on afterwards");
    expect(all[3].overtaken >= seeds && all[3].lane_changes >= 2 * seeds, "Lane change: overtakes and returns");
    expect(all[3].aeb_events == 0,             "Lane change: no emergency braking");
    expect(all[4].averageKph() > 3.0f && all[4].averageKph() < 25.0f, "Traffic jam: stop-and-go speed");
    expect(all[4].aeb_events == 0,             "Traffic jam: no emergency braking");
    expect(all[5].yields >= seeds,             "Pedestrian crossing: yields");
    expect(all[5].averageKph() > 10.0f,        "Pedestrian crossing: makes progress");
    expect(all[6].red_light_stops >= seeds,    "Intersection: stops at the red light");
    expect(all[6].averageKph() > 15.0f,        "Intersection: drives on at green");
    expect(all[7].merged >= seeds,             "Highway merge: vehicles join the main road");
    expect(all[7].averageKph() > 70.0f,        "Highway merge: traffic keeps flowing");

    // ─── A whole session: auto-cycle through everything, twice ─────────
    {
        Metrics m;
        Simulation sim;
        Receivers r;
        expect(sim.init() && r.connect(sim.bus()), "session starts");
        Observer observer(m);
        std::set<int> seen;
        for (int i = 0; i < static_cast<int>(700.0f / Simulation::kStep); ++i) {
            sim.step();
            observer.look(r);
            seen.insert(r.cfg.read().run_id > 0 ? r.ego.read().scenario_index : -1);
        }
        expect(seen.size() == 8, "auto-cycle visits all scenarios");
        expectSafe(m, "Session with auto-cycle");
    }

    // ─── An impatient operator: switches at arbitrary moments ──────────
    {
        Metrics m;
        Simulation sim;
        Receivers r;
        expect(sim.init() && r.connect(sim.bus()), "session starts");
        Observer observer(m);
        uint32 x = 12345;
        for (int i = 0; i < static_cast<int>(300.0f / Simulation::kStep); ++i) {
            x = x * 1664525u + 1013904223u;
            if ((x >> 16) % 200 == 0) {
                switch ((x >> 8) % 4) {
                    case 0:  sim.scenario().nextScenario(); break;
                    case 1:  sim.scenario().prevScenario(); break;
                    case 2:  sim.scenario().restartScenario(); break;
                    default: sim.scenario().setScenario(static_cast<int>((x >> 4) % 8)); break;
                }
            }
            sim.step();
            observer.look(r);
        }
        expectSafe(m, "Random scenario switching");
    }

    // ─── Same seed, same drive ─────────────────────────────────────────
    {
        const auto fingerprint = [](uint32 seed) {
            Simulation sim;
            sim.scenario().setSeed(seed);
            Receivers r;
            sim.init();
            r.connect(sim.bus());
            sim.scenario().setScenario(1);
            for (int i = 0; i < 1800; ++i) sim.step();
            double sum = r.ego.read().world_y;
            const auto& o = r.objects.read();
            for (size_t i = 0; i < o.count; ++i) sum = sum * 1.0001 + o.objects[i].s;
            return sum;
        };
        expect(fingerprint(5) == fingerprint(5), "equal seeds give equal drives");
        expect(fingerprint(5) != fingerprint(6), "different seeds give different drives");
    }

    if (failures) std::printf("\n%d check(s) FAILED\n", failures);
    else          std::printf("\nAll checks passed.\n");
    return failures ? 1 : 0;
}
