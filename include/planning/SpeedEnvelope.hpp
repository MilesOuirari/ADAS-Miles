#ifndef ADAS_PLANNING_SPEED_ENVELOPE_HPP
#define ADAS_PLANNING_SPEED_ENVELOPE_HPP

/**
 * @file SpeedEnvelope.hpp
 * @brief Highest speed the road allows at every point of the window ahead.
 *
 * Speed limit and lateral acceleration in bends, propagated backwards with a
 * comfortable deceleration so that the vehicle has slowed down BEFORE the bend.
 */

#include "data/DataModels.hpp"
#include "world/RoadMath.hpp"
#include "planning/CarFollowing.hpp"
#include <array>

namespace adas::planning {

class SpeedEnvelope {
public:
    static constexpr float32 kMaxBendAccel = 2.0f;   ///< Lateral, leaves some reserve to 2.2 [m/s²]
    static constexpr float32 kBendDecel    = 1.2f;   ///< [m/s²]

    void build(const RoadGeometry& road, float32 limit) {
        limit_ = limit;
        count_ = road.count;
        if (count_ == 0) return;
        start_ = road.samples[0].s;
        float32 next = limit * limit;
        for (size_t i = count_; i-- > 0;) {
            const float32 curvature = std::max(std::abs(road.samples[i].curvature), 1.0e-5f);
            next   = std::min({ limit * limit, kMaxBendAccel / curvature,
                                next + 2.0f * kBendDecel * kRoadSampleStep });
            v_[i]  = std::sqrt(next);
        }
    }

    /// Acceleration on an open road at position s.
    float32 freeAccel(float32 s, float32 v) const {
        float32 v_ref = limit_;
        float32 slope = 0.0f;
        if (count_ > 1) {
            const float32 f = std::clamp((s - start_) / kRoadSampleStep, 0.0f, static_cast<float32>(count_ - 1));
            const size_t  i = std::min(static_cast<size_t>(f), count_ - 2);
            slope = (v_[i + 1] - v_[i]) / kRoadSampleStep;
            v_ref = v_[i] + slope * (f - static_cast<float32>(i)) * kRoadSampleStep;
        }
        v_ref = std::max(v_ref, 1.0f);
        const float32 ratio = v / v_ref;
        const float32 pull  = comfortAccel(v) * (1.0f - ratio * ratio * ratio * ratio);
        const float32 track = slope * v + 0.8f * (v_ref - v);
        return std::max(std::min(pull, track), -2.5f);
    }

    float32 speedAt(float32 s) const {
        if (count_ == 0) return limit_;
        const float32 f = std::clamp((s - start_) / kRoadSampleStep, 0.0f, static_cast<float32>(count_ - 1));
        return v_[static_cast<size_t>(f)];
    }

private:
    std::array<float32, kMaxRoadSamples> v_{};
    size_t  count_ = 0;
    float32 start_ = 0.0f;
    float32 limit_ = 0.0f;
};

} // namespace adas::planning

#endif // ADAS_PLANNING_SPEED_ENVELOPE_HPP
