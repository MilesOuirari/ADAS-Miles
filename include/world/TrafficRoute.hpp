#ifndef ADAS_WORLD_TRAFFIC_ROUTE_HPP
#define ADAS_WORLD_TRAFFIC_ROUTE_HPP

/**
 * @file TrafficRoute.hpp
 * @brief The fixed installations along the road: junctions with their signals,
 *        zebra crossings, on-ramps and speed signs, generated endlessly.
 */

#include "data/DataModels.hpp"
#include "world/RoadMath.hpp"
#include "world/TrafficModel.hpp"
#include <vector>

namespace adas::traffic {

struct Junction {
    static constexpr float32 kAreaBegin   = 6.0f;    ///< Crossing road, behind the stop line [m]
    static constexpr float32 kAreaEnd     = 20.0f;
    static constexpr float32 kYellowTime  = 3.0f;    ///< [s]

    float32           stop_line_s = 0.0f;
    TrafficLightState state       = TrafficLightState::GREEN;
    float32           timer       = 0.0f;            ///< Seconds until the state changes
    float32           red_for     = 0.0f;            ///< Seconds since it turned red
    float32           green_time  = 15.0f;
    float32           red_time    = 10.0f;
    float32           next_arrival[2] = { 0.0f, 0.0f };   ///< Crossing traffic, per direction [s]
    boolean           crossing_inside = false;       ///< Crossing traffic on the main road
    int               walkers_inside  = 0;           ///< Pedestrians walking across the side road
};

struct Zebra {
    static constexpr float32 kHalfWidth  = 2.0f;
    static constexpr float32 kStopBefore = 5.0f;     ///< Stop position, measured from the centre [m]

    enum class Phase : uint8 {
        IDLE,      ///< People may be waiting, traffic flows
        REQUEST,   ///< People want to cross: traffic that can stop comfortably does
        OCCUPIED   ///< People are crossing
    };

    float32 s         = 0.0f;
    Phase   phase     = Phase::IDLE;
    float32 in_phase  = 0.0f;                        ///< Seconds in the current phase
    float32 patience  = 0.0f;                        ///< Idle time before crossing without the ego around [s]
    float32 rest      = 0.0f;                        ///< Traffic has priority for this long after a crossing [s]
    boolean populated = false;

    float32 stopS() const { return s - kStopBefore; }
};

struct Ramp {
    static constexpr float32 kApproach = 110.0f;     ///< Visible curve leading to the acceleration lane [m]

    float32 start_s      = 0.0f;
    float32 end_s        = 0.0f;
    float32 next_arrival = 0.0f;                     ///< [s]

    /// Lateral position of the ramp's centre: a parabola that comes in from the
    /// right and is tangential to the acceleration lane at start_s.
    static float32 centre(float32 start_s, float32 s) {
        const float32 x = std::max(0.0f, start_s - s);
        return kRampLaneCenter + 0.00215f * x * x;
    }
};

class Route {
public:
    void reset(const ScenarioConfig& cfg) {
        cfg_ = cfg;
        rng_.seed(cfg.seed ^ 0x5bd1e995u);
        junctions_.clear(); zebras_.clear(); ramps_.clear(); signs_.clear();
        next_sign_ = 50.0f;

        const boolean staged = cfg.type == ScenarioType::INTERSECTION;
        next_junction_ = staged ? 150.0f : rng_.uniform(130.0f, 170.0f);
        next_zebra_    = 95.0f;
        next_ramp_     = 60.0f;
        extend(0.0f);

        if (!junctions_.empty()) {
            // The ego meets the first light red. In the intersection scenario it
            // turns yellow 57 m ahead of the ego: a relaxed 2 m/s² stop at 50 km/h,
            // too far away to slip through. In town the moment varies.
            Junction& first = junctions_.front();
            const float32 v = std::max(cfg.initial_speed / 3.6f, 5.0f);
            const float32 yellow_at = staged ? 57.0f : rng_.uniform(55.0f, 95.0f);
            first.state = TrafficLightState::GREEN;
            first.timer = std::max(0.5f, (first.stop_line_s - 0.5f * kEgoLength - yellow_at) / v);
            if (staged) first.red_time = 9.0f;
        }
    }

    void update(float32 ego_s, float32 dt) {
        extend(ego_s);
        const auto drop = [ego_s](auto& list, auto end) {
            while (!list.empty() && end(list.front()) < ego_s - kBehind) list.erase(list.begin());
        };
        drop(junctions_, [](const Junction& j) { return j.stop_line_s + Junction::kAreaEnd; });
        drop(zebras_,    [](const Zebra& z)    { return z.s + Zebra::kHalfWidth; });
        drop(ramps_,     [](const Ramp& r)     { return r.end_s; });
        drop(signs_,     [](const SpeedSign& s) { return s.s; });
        for (Junction& j : junctions_) advanceSignal(j, dt);
    }

    std::vector<Junction>&       junctions()       { return junctions_; }
    std::vector<Zebra>&          zebras()          { return zebras_; }
    std::vector<Ramp>&           ramps()           { return ramps_; }
    const std::vector<Junction>& junctions() const { return junctions_; }
    const std::vector<Zebra>&    zebras()    const { return zebras_; }
    const std::vector<Ramp>&     ramps()     const { return ramps_; }

    RoadFeatures features(float32 ego_s) const {
        const float32 horizon = ego_s + kAhead;
        RoadFeatures f;
        for (const Junction& j : junctions_) {
            if (j.stop_line_s < horizon && f.intersection_count < f.intersections.size())
                f.intersections[f.intersection_count++] = { j.stop_line_s, j.state, std::max(0.0f, j.timer) };
        }
        for (const Zebra& z : zebras_) {
            if (z.s < horizon && f.crosswalk_count < f.crosswalks.size())
                f.crosswalks[f.crosswalk_count++] = { z.s, z.phase == Zebra::Phase::OCCUPIED };
        }
        for (const Ramp& r : ramps_) {
            if (r.start_s - Ramp::kApproach < horizon && f.ramp_count < f.ramps.size())
                f.ramps[f.ramp_count++] = { r.start_s, r.end_s };
        }
        for (const SpeedSign& s : signs_) {
            if (s.s < horizon && f.sign_count < f.signs.size()) f.signs[f.sign_count++] = s;
        }
        return f;
    }

private:
    static constexpr float32 kBehind      = 130.0f;   ///< Installations are kept this far behind the ego [m]
    static constexpr float32 kAhead       = 450.0f;   ///< Published this far ahead: the end of RoadGeometry [m]
    static constexpr float32 kSignSpacing = 400.0f;

    void extend(float32 ego_s) {
        const float32 horizon = ego_s + kAhead + 400.0f;   // signs must know what comes behind them

        while (cfg_.has_intersection && next_junction_ < horizon) {
            const boolean staged = cfg_.type == ScenarioType::INTERSECTION;
            Junction j;
            j.stop_line_s = next_junction_;
            j.green_time  = rng_.uniform(13.0f, 17.0f);
            j.red_time    = rng_.uniform(9.0f, 12.0f);
            float32 at = rng_.uniform(0.0f, j.green_time + Junction::kYellowTime + j.red_time);
            if (at < j.green_time) {
                j.state = TrafficLightState::GREEN;
                j.timer = j.green_time - at;
            } else if ((at -= j.green_time) < Junction::kYellowTime) {
                j.state = TrafficLightState::YELLOW;
                j.timer = Junction::kYellowTime - at;
            } else {
                j.state   = TrafficLightState::RED;
                j.red_for = at - Junction::kYellowTime;
                j.timer   = j.red_time - j.red_for;
            }
            j.next_arrival[0] = rng_.uniform(0.0f, 3.0f);
            j.next_arrival[1] = rng_.uniform(0.0f, 3.0f);
            junctions_.push_back(j);
            next_junction_ += staged ? 250.0f : rng_.uniform(220.0f, 280.0f);
        }

        while (cfg_.type == ScenarioType::PEDESTRIAN_CROSSING && next_zebra_ < horizon) {
            Zebra z;
            z.s        = next_zebra_;
            z.patience = rng_.uniform(3.0f, 9.0f);
            zebras_.push_back(z);
            next_zebra_ += rng_.uniform(160.0f, 200.0f);
        }

        while (cfg_.type == ScenarioType::HIGHWAY_MERGE && next_ramp_ < horizon) {
            Ramp r;
            r.start_s = next_ramp_;
            r.end_s   = next_ramp_ + rng_.uniform(235.0f, 250.0f);
            ramps_.push_back(r);
            next_ramp_ += rng_.uniform(450.0f, 500.0f);
        }

        while (next_sign_ < ego_s + kAhead) {
            signs_.push_back({ clearSpot(next_sign_), static_cast<int>(std::lround(cfg_.speed_limit)) });
            next_sign_ += kSignSpacing;
        }
    }

    /// A sign must not stand on a side road, a crossing or a ramp: if s does, take the last spot before it.
    float32 clearSpot(float32 s) const {
        for (const Junction& j : junctions_)
            if (s > j.stop_line_s - 4.0f && s < j.stop_line_s + Junction::kAreaEnd + 6.0f) return j.stop_line_s - 4.0f;
        for (const Zebra& z : zebras_)
            if (std::fabs(s - z.s) < 6.0f) return z.s - 6.0f;
        for (const Ramp& r : ramps_)
            if (s > r.start_s - 35.0f && s < r.end_s + 15.0f) return r.start_s - 35.0f;
        return s;
    }

    static void advanceSignal(Junction& j, float32 dt) {
        j.timer -= dt;
        if (j.state == TrafficLightState::RED) j.red_for += dt;
        if (j.timer > 0.0f) return;

        switch (j.state) {
            case TrafficLightState::GREEN:
                j.state = TrafficLightState::YELLOW;
                j.timer += Junction::kYellowTime;
                break;
            case TrafficLightState::YELLOW:
                j.state   = TrafficLightState::RED;
                j.red_for = 0.0f;
                j.timer  += j.red_time;
                break;
            case TrafficLightState::RED:
                // Never give green into a junction that is still being crossed.
                if (j.crossing_inside) { j.timer = 0.0f; break; }
                j.state = TrafficLightState::GREEN;
                j.timer += j.green_time;
                break;
        }
    }

    ScenarioConfig cfg_;
    Rng            rng_;
    std::vector<Junction>  junctions_;
    std::vector<Zebra>     zebras_;
    std::vector<Ramp>      ramps_;
    std::vector<SpeedSign> signs_;
    float32 next_junction_ = 0.0f;
    float32 next_zebra_    = 0.0f;
    float32 next_ramp_     = 0.0f;
    float32 next_sign_     = 0.0f;
};

} // namespace adas::traffic

#endif // ADAS_WORLD_TRAFFIC_ROUTE_HPP
