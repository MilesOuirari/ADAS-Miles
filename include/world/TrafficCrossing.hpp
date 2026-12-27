#ifndef ADAS_WORLD_TRAFFIC_CROSSING_HPP
#define ADAS_WORLD_TRAFFIC_CROSSING_HPP

/**
 * @file TrafficCrossing.hpp
 * @brief Traffic on the side roads: arrives, queues at its own stop line and
 *        crosses the main road while the main road has a red light.
 */

#include "world/TrafficRoute.hpp"
#include <vector>

namespace adas::traffic {

class CrossTraffic {
public:
    static constexpr float32 kAppearAt = 46.0f;   ///< |d| where vehicles enter and leave the world [m]

    void reset(uint32 seed) {
        rng_.seed(seed ^ 0x2545f491u);
        vehicles_.clear();
    }

    size_t count() const { return vehicles_.size(); }

    /// `capacity`: how many more vehicles may appear. `bodies`: everything on the main road.
    void update(std::vector<Junction>& junctions, const std::vector<Body>& bodies,
                float32 ego_s, size_t capacity, uint32& next_id, float32 dt) {
        for (Junction& j : junctions) {
            const float32 y = j.stop_line_s - ego_s;
            if (y > -55.0f && y < 235.0f) spawn(j, capacity, next_id, dt);
        }

        // Accelerations first, then motion: everybody reacts to the same instant.
        for (Vehicle& c : vehicles_) {
            Junction* j = junctionAt(junctions, c.stop_line_s);
            c.accel = j ? acceleration(c, *j, bodies, dt) : 0.0f;
        }
        for (Vehicle& c : vehicles_) {
            const float32 v = std::max(0.0f, c.speed + c.accel * dt);
            c.accel = (v - c.speed) / dt;
            c.speed = v;
            c.u    += v * dt;
            c.brake_light = c.accel < -0.7f || (v < 0.3f && c.accel < 0.3f);
        }

        vehicles_.erase(std::remove_if(vehicles_.begin(), vehicles_.end(), [ego_s](const Vehicle& c) {
            const float32 y = c.laneS() - ego_s;
            return c.u > kAppearAt || y < -80.0f || y > 260.0f;
        }), vehicles_.end());

        for (Junction& j : junctions) {
            j.crossing_inside = std::any_of(vehicles_.begin(), vehicles_.end(), [&j](const Vehicle& c) {
                return c.stop_line_s == j.stop_line_s && c.front() > kStopLine + 1.0f && c.rear() < kClearAt;
            });
        }
    }

    void publish(ObjectList& list, float32 ego_s, float32 ego_d) const {
        for (const Vehicle& c : vehicles_) {
            if (list.count >= kMaxObjects) return;
            ObjectData& o = list.objects[list.count++];
            o = {};
            o.id = c.id;           o.class_id = c.class_id;   o.variant = c.variant;
            o.s = c.laneS();       o.d = c.direction * c.u;
            o.y = o.s - ego_s;     o.x = o.d - ego_d;
            o.length = c.length;   o.width = c.width;         o.height = c.height;
            o.yaw = c.direction * 1.57079633f;
            o.lateral_speed = c.direction * c.speed;
            o.braking = c.brake_light;
        }
    }

private:
    static constexpr float32 kStopLine = -12.5f;   ///< Along the direction of travel, 0 = centre of the main road [m]
    static constexpr float32 kClearAt  = 9.5f;     ///< Rear beyond this: main road free again [m]
    static constexpr float32 kAllRed   = 1.2f;     ///< Both roads red before crossing traffic starts [s]

    /// Moves along u, which grows in driving direction; d = direction * u.
    struct Vehicle {
        uint32      id = 0;
        ObjectClass class_id = ObjectClass::CAR;
        uint32      variant  = 0;
        float32     length = 4.5f, width = 1.85f, height = 1.5f;
        float32     stop_line_s = 0.0f;      ///< Identifies the junction
        float32     direction   = 1.0f;
        float32     u = -kAppearAt, speed = 0.0f, accel = 0.0f;
        boolean     brake_light = false;
        Driver      driver;

        float32 front() const { return u + 0.5f * length; }
        float32 rear()  const { return u - 0.5f * length; }
        /// Right-hand traffic on the side road, too: whoever drives towards +d uses the near lane.
        float32 laneS() const { return stop_line_s + (direction > 0.0f ? 9.5f : 16.5f); }
    };

    static Junction* junctionAt(std::vector<Junction>& junctions, float32 stop_line_s) {
        for (Junction& j : junctions) if (j.stop_line_s == stop_line_s) return &j;
        return nullptr;
    }

    const Vehicle* leaderOf(const Vehicle& c) const {
        const Vehicle* best = nullptr;
        for (const Vehicle& o : vehicles_) {
            if (o.stop_line_s != c.stop_line_s || o.direction != c.direction || o.u <= c.u) continue;
            if (!best || o.u < best->u) best = &o;
        }
        return best;
    }

    void spawn(Junction& j, size_t capacity, uint32& next_id, float32 dt) {
        for (int side = 0; side < 2; ++side) {
            j.next_arrival[side] -= dt;
            if (j.next_arrival[side] > 0.0f || vehicles_.size() >= capacity) continue;

            Vehicle c;
            c.stop_line_s = j.stop_line_s;
            c.direction   = side == 0 ? 1.0f : -1.0f;
            const Vehicle* last = leaderOf(c);
            if (last && last->rear() < -kAppearAt + 14.0f) continue;    // side road is full

            c.id      = next_id++;
            c.variant = rng_.bits();
            if (rng_.chance(0.1f)) {
                c.class_id = ObjectClass::BIKE;
                c.length = 2.2f; c.width = 0.8f; c.height = 1.6f;
            }
            c.driver.desired_speed = rng_.uniform(10.0f, 11.5f);
            c.driver.max_accel     = rng_.uniform(2.1f, 2.6f);
            c.driver.comfort_decel = 2.2f;
            c.driver.headway       = rng_.uniform(1.0f, 1.3f);
            c.speed = last ? std::min(c.driver.desired_speed * 0.9f, last->speed + 3.0f)
                           : c.driver.desired_speed * 0.9f;
            vehicles_.push_back(c);
            j.next_arrival[side] = rng_.uniform(3.0f, 8.0f);
        }
    }

    /// Conservative time until a crossing vehicle has left the main road.
    static float32 clearTime(const Vehicle& c) {
        constexpr float32 kAccel = 1.7f, kSpeed = 9.5f;
        const float32 distance = kClearAt - c.rear();
        if (distance <= 0.0f) return 0.0f;
        const float32 v  = std::min(c.speed, kSpeed);
        const float32 t1 = (kSpeed - v) / kAccel;
        const float32 d1 = (v + 0.5f * kAccel * t1) * t1;
        if (d1 >= distance) return (std::sqrt(v * v + 2.0f * kAccel * distance) - v) / kAccel;
        return t1 + (distance - d1) / kSpeed;
    }

    static boolean mainRoadClear(const Junction& j, const std::vector<Body>& bodies) {
        for (const Body& b : bodies) {
            if (b.front() < j.stop_line_s + 0.2f || b.rear() > j.stop_line_s + Junction::kAreaEnd + 0.5f) continue;
            const boolean overshot = b.speed < 0.3f && b.front() < j.stop_line_s + Junction::kAreaBegin - 1.0f;
            if (!overshot) return false;
        }
        return true;
    }

    float32 acceleration(const Vehicle& c, const Junction& j, const std::vector<Body>& bodies, float32 dt) const {
        const float32 v  = c.speed;
        const float32 v0 = c.driver.desired_speed;
        const Vehicle* leader = leaderOf(c);

        float32 a    = freeRoadAccel(v, v0, c.driver);
        float32 safe = kNoLimit;
        if (leader) {
            const float32 gap = leader->rear() - c.front();
            a    = std::min(a, followAccel(v, v0, gap, leader->speed, c.driver));
            safe = std::min(safe, safeAccel(v, gap, leader->speed, dt));
        }

        const float32 to_line = kStopLine - c.front();
        const boolean clear   = mainRoadClear(j, bodies) && j.walkers_inside == 0;
        if (to_line > -0.3f) {
            float32 need = clearTime(c);
            if (leader && leader->rear() < kClearAt) need = std::max(need, clearTime(*leader) + 2.0f);
            const boolean go = clear && j.state == TrafficLightState::RED &&
                               j.red_for > kAllRed && j.timer > need + 0.8f;
            if (!go) {
                a    = std::min(a, followAccel(v, v0, to_line + c.driver.min_gap - 0.5f, 0.0f, c.driver));
                safe = std::min(safe, safeAccel(v, to_line + kSafetyMargin, 0.0f, dt));
            }
        } else if (!clear) {
            // Somebody entered against the red light: stay off the main road if still possible.
            const float32 to_edge = -(kRoadHalfWidth + 0.6f) - c.front();
            if (to_edge > 0.0f && requiredDecel(v, to_edge) < 7.0f) a = -std::max(3.0f, requiredDecel(v, to_edge));
        }
        return std::clamp(std::min(a, safe), -kMaxBrake, c.driver.max_accel);
    }

    Rng                  rng_;
    std::vector<Vehicle> vehicles_;
};

} // namespace adas::traffic

#endif // ADAS_WORLD_TRAFFIC_CROSSING_HPP
