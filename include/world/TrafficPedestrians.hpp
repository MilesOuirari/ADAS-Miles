#ifndef ADAS_WORLD_TRAFFIC_PEDESTRIANS_HPP
#define ADAS_WORLD_TRAFFIC_PEDESTRIANS_HPP

/**
 * @file TrafficPedestrians.hpp
 * @brief People: strolling along the pavement, waiting at zebra crossings and
 *        crossing the road when the approaching traffic is able to stop.
 */

#include "world/TrafficRoute.hpp"
#include <vector>

namespace adas::traffic {

class Pedestrians {
public:
    void reset(const ScenarioConfig& cfg, Route& route, uint32& next_id) {
        rng_.seed(cfg.seed ^ 0x9e3779b9u);
        people_.clear();
        next_stroller_ = 0.0f;
        strollers_wanted_ = cfg.type == ScenarioType::CITY_DRIVING        ? 9
                          : cfg.type == ScenarioType::PEDESTRIAN_CROSSING ? 8
                          : cfg.type == ScenarioType::INTERSECTION        ? 7 : 0;
        for (int tries = 0; strollers() < strollers_wanted_ && tries < 200; ++tries) {
            addStroller(route, rng_.uniform(-75.0f, 250.0f), rng_.chance(0.5f) ? 1 : -1, next_id);
        }
    }

    size_t count() const { return people_.size(); }

    /// `bodies` holds everything on the main road, the ego vehicle first.
    void update(Route& route, const std::vector<Body>& bodies, uint32& next_id, float32 dt) {
        const Body& ego = bodies.front();

        for (Zebra& z : route.zebras()) {
            if (!z.populated && z.s - ego.s < 255.0f) {
                z.populated = true;
                addWaitingGroup(z, next_id);
            }
            updateZebra(z, bodies, dt);
        }

        for (Person& p : people_) decide(p, route, bodies);
        for (Person& p : people_) move(p, dt);

        for (Junction& j : route.junctions()) {
            j.walkers_inside = static_cast<int>(std::count_if(people_.begin(), people_.end(), [&j](const Person& p) {
                return p.s > j.stop_line_s + Junction::kAreaBegin && p.s < j.stop_line_s + Junction::kAreaEnd;
            }));
        }

        people_.erase(std::remove_if(people_.begin(), people_.end(), [&ego](const Person& p) {
            return p.s < ego.s - 80.0f || p.s > ego.s + 260.0f;
        }), people_.end());

        next_stroller_ -= dt;
        if (next_stroller_ <= 0.0f && strollers() < strollers_wanted_) {
            next_stroller_ = rng_.uniform(0.5f, 2.0f);
            // Whoever walks towards the ego appears ahead, a faster ego leaves the others behind anyway.
            if (ego.speed > 1.0f || rng_.chance(0.5f)) {
                addStroller(route, ego.s + rng_.uniform(222.0f, 250.0f), rng_.chance(0.5f) ? 1 : -1, next_id);
            } else {
                addStroller(route, ego.s - rng_.uniform(72.0f, 78.0f), 1, next_id);
            }
        }
    }

    void publish(ObjectList& list, float32 ego_s, float32 ego_d) const {
        for (const Person& p : people_) {
            if (list.count >= kMaxObjects) return;
            ObjectData& o = list.objects[list.count++];
            o = {};
            o.id = p.id;          o.class_id = ObjectClass::PEDESTRIAN;   o.variant = p.variant;
            o.s = p.s;            o.d = p.d;
            o.y = o.s - ego_s;    o.x = p.d - ego_d;
            o.length = kLength;   o.width = kWidth;                       o.height = p.height;
            o.yaw = p.heading;
            o.speed = p.v_s;      o.lateral_speed = p.v_d;                o.accel = p.a_s;
        }
    }

private:
    static constexpr float32 kLength = 0.5f, kWidth = 0.6f;
    static constexpr float32 kKerb        = 8.3f;    ///< |d| of people waiting to cross
    static constexpr float32 kInnerTrack  = 9.15f;   ///< |d| of those walking in driving direction
    static constexpr float32 kOuterTrack  = 9.95f;   ///< |d| of those walking against it
    static constexpr float32 kOffRoad     = 7.4f;    ///< |d| beyond which a person has left the carriageway
    static constexpr int     kSlots       = 5;       ///< People side by side on a zebra crossing
    static constexpr float32 kSlotSpacing = 0.75f;
    static constexpr float32 kPi          = 3.14159265f;

    enum class Activity : uint8 {
        STROLL,    ///< Walking along the pavement
        TO_KERB,   ///< Leaving the pavement for a free spot at a crossing
        WAIT,      ///< Standing at the kerb
        CROSS,     ///< On the way to the opposite pavement
        JOIN       ///< Across, waiting for room to turn into the stream of strollers
    };

    struct Person {
        uint32   id = 0;
        uint32   variant = 0;
        float32  height  = 1.75f;
        Activity activity = Activity::STROLL;
        float64  s = 0.0;                              ///< In single precision small steps vanish after some 20 km
        float32  d = 0.0f, heading = 0.0f;
        float32  speed = 0.0f, walking_speed = 1.4f;
        float32  target_speed = 0.0f;
        float32  goal_s = 0.0f, goal_d = 0.0f;         ///< TO_KERB, CROSS: where to end up
        float32  aim_s  = 0.0f, aim_d  = 0.0f;         ///< Point to walk towards right now
        float32  v_s = 0.0f, v_d = 0.0f, a_s = 0.0f;   ///< Actual motion during the last cycle
        int      direction = 1;                        ///< Strolling: +1 with, -1 against the traffic
        float32  zebra_s = -1e9f;                      ///< Crossing this person uses or has just used
        float32  delay   = 0.0f;                       ///< Reaction time before stepping out [s]
        float32  side() const { return d >= 0.0f ? 1.0f : -1.0f; }
    };

    static float32 slotS(const Zebra& z, int slot) {
        return z.s + (static_cast<float32>(slot) - 0.5f * static_cast<float32>(kSlots - 1)) * kSlotSpacing;
    }

    Person makePerson(uint32& next_id) {
        Person p;
        p.id            = next_id++;
        p.variant       = rng_.bits();
        p.height        = rng_.uniform(1.65f, 1.85f);
        p.walking_speed = rng_.uniform(1.3f, 1.6f);
        return p;
    }

    int strollers() const {
        return static_cast<int>(std::count_if(people_.begin(), people_.end(), [](const Person& p) {
            return p.activity == Activity::STROLL;
        }));
    }

    void addStroller(const Route& route, float32 s, int direction, uint32& next_id) {
        const float32 side = rng_.chance(0.5f) ? 1.0f : -1.0f;
        const float32 d    = side * (direction > 0 ? kInnerTrack : kOuterTrack);
        for (const Person& o : people_) {
            if (std::fabs(o.s - s) < 2.5f && o.d * side > 0.0f) return;
        }
        for (const Junction& j : route.junctions()) {
            if (s > j.stop_line_s + Junction::kAreaBegin - 2.5f && s < j.stop_line_s + Junction::kAreaEnd + 2.5f) return;
        }
        Person p = makePerson(next_id);
        p.s = s;
        p.d = d;
        p.direction = direction;
        p.heading   = direction > 0 ? 0.0f : kPi;
        p.speed     = p.walking_speed;
        p.v_s       = static_cast<float32>(direction) * p.speed;
        people_.push_back(p);
    }

    void addWaitingGroup(const Zebra& z, uint32& next_id) {
        const int     people = 2 + rng_.index(3);
        const float32 side   = rng_.chance(0.5f) ? 1.0f : -1.0f;
        int slots[kSlots] = { 0, 1, 2, 3, 4 };
        for (int i = kSlots - 1; i > 0; --i) std::swap(slots[i], slots[rng_.index(i + 1)]);
        for (int i = 0; i < people; ++i) {
            Person p   = makePerson(next_id);
            p.activity = Activity::WAIT;
            p.zebra_s  = z.s;
            p.s        = slotS(z, slots[i]);
            // Mostly one group; now and then somebody waits on the other side.
            p.d        = (rng_.chance(0.75f) ? side : -side) * kKerb;
            p.heading  = p.d > 0.0f ? -0.5f * kPi : 0.5f * kPi;
            people_.push_back(p);
        }
    }

    // ─── Zebra crossings ───────────────────────────────────────────────

    boolean anybody(const Zebra& z, Activity activity) const {
        return std::any_of(people_.begin(), people_.end(), [&](const Person& p) {
            return p.zebra_s == z.s && p.activity == activity;
        });
    }

    /// Nobody is on the crossing or so close to it that stopping would be uncomfortable.
    static boolean trafficCanStop(const Zebra& z, const std::vector<Body>& bodies) {
        for (const Body& b : bodies) {
            if (b.rear() > z.s + Zebra::kHalfWidth + 0.5f) continue;
            const float32 distance = z.stopS() - b.front();
            if (distance >= stoppingDistance(b.speed, 2.3f) + 0.25f * b.speed) continue;
            if (b.speed < 0.3f && b.front() < z.s - Zebra::kHalfWidth - 0.5f) continue;
            return false;
        }
        return true;
    }

    void updateZebra(Zebra& z, const std::vector<Body>& bodies, float32 dt) {
        const Body&   ego      = bodies.front();
        const float32 distance = z.stopS() - ego.front();
        const float32 arrival  = distance / std::max(ego.speed, 8.0f);
        z.in_phase += dt;
        z.rest     -= dt;

        const auto enter = [&z](Zebra::Phase phase) { z.phase = phase; z.in_phase = 0.0f; };
        switch (z.phase) {
            case Zebra::Phase::IDLE: {
                if (!anybody(z, Activity::WAIT)) { z.in_phase = 0.0f; break; }
                // People save the crossing for the moment the ego arrives. Only if it
                // is far away, gone, or has been standing around for ages, they just go.
                const boolean ego_near = distance > 0.0f && arrival < 7.5f;
                const boolean ego_away = distance < -15.0f || arrival > 40.0f || z.in_phase > 45.0f;
                if (ego_near ? z.rest <= 0.0f : ego_away && z.in_phase > z.patience)
                    enter(Zebra::Phase::REQUEST);
                break;
            }
            case Zebra::Phase::REQUEST: {
                // The latest moment at which the ego can still stop with a moderate 1.8 m/s².
                const boolean ego_due = distance < 0.0f ||
                    distance < stoppingDistance(ego.speed, 1.8f) + 0.6f * ego.speed;
                if ((ego_due || z.in_phase > 3.0f) && trafficCanStop(z, bodies)) {
                    enter(Zebra::Phase::OCCUPIED);
                    for (Person& p : people_) {
                        if (p.zebra_s != z.s || p.activity != Activity::WAIT) continue;
                        p.activity = Activity::CROSS;
                        p.delay    = rng_.uniform(0.0f, 1.2f);
                        p.goal_s   = p.s;
                        p.goal_d   = -p.side() * kInnerTrack;
                    }
                }
                break;
            }
            case Zebra::Phase::OCCUPIED: {
                const boolean busy = std::any_of(people_.begin(), people_.end(), [&z](const Person& p) {
                    return p.zebra_s == z.s && p.activity == Activity::CROSS &&
                           p.d * (p.goal_d > 0.0f ? 1.0f : -1.0f) < kOffRoad;
                });
                if (!busy) {
                    z.patience = rng_.uniform(6.0f, 14.0f);
                    z.rest     = 15.0f;
                    enter(Zebra::Phase::IDLE);
                }
                break;
            }
        }
    }

    // ─── Individual behaviour ──────────────────────────────────────────

    void decide(Person& p, const Route& route, const std::vector<Body>& bodies) {
        const float32 offset = static_cast<float32>(std::fabs(p.goal_s - p.s));
        const float32 left   = std::hypot(offset, p.goal_d - p.d);
        p.target_speed = p.walking_speed;
        p.aim_s        = p.goal_s;
        p.aim_d        = p.goal_d;
        switch (p.activity) {
            case Activity::STROLL:
                p.aim_s = p.s + 3.0f * static_cast<float32>(p.direction);
                p.aim_d = p.side() * (p.direction > 0 ? kInnerTrack : kOuterTrack);
                if (sideRoadBlocked(p, route) || peopleArriving(p, route)) p.target_speed = 0.0f;
                maybeJoinWaiting(p, route);
                break;
            case Activity::TO_KERB:
                // Along the pavement first, then straight to the kerb: others are waiting left and right.
                if (offset > 0.08f && std::fabs(p.d) > kInnerTrack - 0.2f) {
                    p.aim_d        = p.d;
                    p.target_speed = std::min(p.walking_speed, 0.05f + 2.0f * offset);
                } else {
                    p.target_speed = std::min(p.walking_speed, 0.05f + 2.0f * left);
                }
                if (left < 0.06f) p.activity = Activity::WAIT;
                break;
            case Activity::WAIT:
                p.aim_s = p.s;
                p.aim_d = p.d - p.side();
                p.target_speed = 0.0f;
                break;
            case Activity::CROSS:
                p.target_speed = std::min(p.walking_speed, 0.05f + 2.0f * left);
                if (left < 0.06f) p.activity = Activity::JOIN;
                if (p.delay > 0.0f || vehicleInTheWay(p, bodies)) p.target_speed = 0.0f;
                break;
            case Activity::JOIN:
                p.aim_d        = 2.0f * p.d;
                p.target_speed = 0.0f;
                if (roomToTurn(p)) {
                    p.activity  = Activity::STROLL;
                    p.direction = 1;
                }
                break;
        }
        if (p.target_speed > 0.0f && personInTheWay(p)) p.target_speed = 0.0f;
    }

    void move(Person& p, float32 dt) {
        p.delay = std::max(0.0f, p.delay - dt);

        // People turn on the spot when standing, so heading and speed are independent.
        const float32 wanted = std::atan2(p.aim_d - p.d, p.aim_s - p.s);
        const float32 error = std::remainder(wanted - p.heading, 2.0f * kPi);
        p.heading = std::remainder(p.heading + std::clamp(error, -4.0f * dt, 4.0f * dt), 2.0f * kPi);

        const float32 target = p.target_speed * std::max(0.0f, std::cos(error));
        p.speed += std::clamp(target - p.speed, -5.0f * dt, 2.5f * dt);

        const float32 v_s = p.speed * std::cos(p.heading);
        p.a_s = (v_s - p.v_s) / dt;
        p.v_s = v_s;
        p.v_d = p.speed * std::sin(p.heading);
        p.s  += p.v_s * dt;
        p.d  += p.v_d * dt;
    }

    boolean personInTheWay(const Person& p) const {
        const auto ahead = [](const Person& a, const Person& b) {
            const float32 c = std::cos(a.heading), n = std::sin(a.heading);
            const float32 along  = (b.s - a.s) * c + (b.d - a.d) * n;
            const float32 across = (b.d - a.d) * c - (b.s - a.s) * n;
            return along > 0.0f && along < 1.3f && std::fabs(across) < 0.72f;
        };
        for (const Person& o : people_) {
            if (o.id == p.id || std::fabs(o.s - p.s) > 2.0f || !ahead(p, o)) continue;
            // Everybody has a place of their own at a crossing: whoever waits there is passed by.
            if (p.activity == Activity::CROSS && o.activity == Activity::WAIT) continue;
            // If both are in each other's way, the one who came first goes first.
            if (!ahead(o, p) || o.id < p.id) return true;
        }
        return false;
    }

    /// People leaving a crossing side by side turn one after the other, the foremost first.
    boolean roomToTurn(const Person& p) const {
        return std::none_of(people_.begin(), people_.end(), [&p](const Person& o) {
            if (o.id == p.id || o.s < p.s || o.d * p.side() < 0.0f) return false;
            return o.activity == Activity::CROSS ? o.s < p.s + 3.2f
                                                 : o.s < p.s + 1.3f && std::fabs(o.d - p.d) < 0.75f;
        });
    }

    /// Strollers wait short of a crossing while others are about to step onto the pavement there.
    boolean peopleArriving(const Person& p, const Route& route) const {
        if (p.direction < 0) return false;
        for (const Zebra& z : route.zebras()) {
            const float32 distance = z.s - Zebra::kHalfWidth - 0.6f - p.s;
            if (distance < 0.0f || distance > 0.5f) continue;
            return std::any_of(people_.begin(), people_.end(), [&](const Person& o) {
                return o.zebra_s == z.s && o.goal_d * p.side() > 0.0f && o.d * p.side() > 4.6f &&
                       (o.activity == Activity::CROSS || o.activity == Activity::JOIN);
            });
        }
        return false;
    }

    /// Self-preservation: do not step in front of a vehicle that is not going to stop.
    static boolean vehicleInTheWay(const Person& p, const std::vector<Body>& bodies) {
        const float32 to = p.goal_d > p.d ? 1.0f : -1.0f;
        for (const Body& b : bodies) {
            const float32 near_edge = (b.d - to * (b.half_width + 0.5f) - p.d) * to;
            if (near_edge < 0.0f || near_edge > 1.2f) continue;
            const float32 distance = p.s - 1.5f - b.front();
            if (b.rear() > p.s + 0.8f || (distance > 0.0f && b.speed < 0.3f)) continue;
            if (distance < b.speed * 3.0f && requiredDecel(b.speed, distance) > 4.5f) return true;
        }
        return false;
    }

    /// The side road may be crossed while its traffic is held back for long enough.
    static boolean sideRoadBlocked(const Person& p, const Route& route) {
        const float32 dir = static_cast<float32>(p.direction);
        for (const Junction& j : route.junctions()) {
            const float32 edge = dir > 0.0f ? j.stop_line_s + Junction::kAreaBegin - 1.0f
                                            : j.stop_line_s + Junction::kAreaEnd + 1.0f;
            const float32 distance = (edge - p.s) * dir;
            if (distance < 0.0f || distance > 0.6f) continue;
            const float32 needed = (Junction::kAreaEnd - Junction::kAreaBegin + 2.6f) / p.walking_speed;
            const boolean enough = j.state == TrafficLightState::GREEN && !j.crossing_inside &&
                                   j.timer + Junction::kYellowTime > needed;
            if (!enough) return true;
        }
        return false;
    }

    /// Somebody walking past a crossing with room at the kerb may decide to use it.
    void maybeJoinWaiting(Person& p, const Route& route) {
        if (p.direction < 0) return;
        for (const Zebra& z : route.zebras()) {
            // Before the waiting group is there, it is unknown which places are free.
            if (!z.populated || p.zebra_s == z.s || p.s < slotS(z, 0) - 1.0f || p.s > z.s) continue;
            p.zebra_s = z.s;                                   // decides only once per crossing
            if (z.phase != Zebra::Phase::IDLE || !rng_.chance(0.6f)) return;
            for (int slot = 0; slot < kSlots; ++slot) {
                const float32 s = slotS(z, slot);
                const boolean taken = std::any_of(people_.begin(), people_.end(), [&](const Person& o) {
                    // On either side: they would meet halfway. Places people are heading for count too.
                    const float32 place = o.activity == Activity::TO_KERB ? o.goal_s : o.s;
                    return o.id != p.id && o.activity != Activity::STROLL && std::fabs(place - s) < 0.5f;
                });
                if (taken || s < p.s) continue;
                p.activity = Activity::TO_KERB;
                p.goal_s   = s;
                p.goal_d   = p.side() * kKerb;
                return;
            }
        }
    }

    Rng                 rng_;
    std::vector<Person> people_;
    int                 strollers_wanted_ = 0;
    float32             next_stroller_    = 0.0f;
};

} // namespace adas::traffic

#endif // ADAS_WORLD_TRAFFIC_PEDESTRIANS_HPP
