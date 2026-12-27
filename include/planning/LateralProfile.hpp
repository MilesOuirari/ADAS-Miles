#ifndef ADAS_PLANNING_LATERAL_PROFILE_HPP
#define ADAS_PLANNING_LATERAL_PROFILE_HPP

/**
 * @file LateralProfile.hpp
 * @brief Quintic lateral move: from any lateral state to rest at a given offset.
 *
 * The minimum-jerk polynomial. For a full lane change (3.5 m) in 4.5 s it peaks
 * at 1.46 m/s, 1.0 m/s² and 2.3 m/s³.
 */

#include "core/TypeDefs.hpp"
#include <algorithm>
#include <cmath>

namespace adas::planning {

struct LateralState {
    float32 d = 0.0f;   ///< [m]
    float32 v = 0.0f;   ///< [m/s]
    float32 a = 0.0f;   ///< [m/s²]
    float32 j = 0.0f;   ///< [m/s³]
};

class LateralProfile {
public:
    LateralProfile() = default;

    /// Rest at d for ever.
    explicit LateralProfile(float32 d) : c0_(d), target_(d) {}

    LateralProfile(const LateralState& from, float32 target, float32 duration)
        : c0_(from.d), c1_(from.v), c2_(0.5f * from.a), target_(target), duration_(duration) {
        const float32 T  = duration;
        const float32 T2 = T * T;
        const float32 T3 = T2 * T;
        const float32 p  = target - (c0_ + c1_ * T + c2_ * T2);
        const float32 q  = -(c1_ + 2.0f * c2_ * T);
        const float32 r  = -2.0f * c2_;
        c3_ = (10.0f * p - 4.0f * q * T + 0.5f * r * T2) / T3;
        c4_ = (-15.0f * p + 7.0f * q * T - r * T2) / (T3 * T);
        c5_ = (6.0f * p - 3.0f * q * T + 0.5f * r * T2) / (T3 * T2);
    }

    /// The quickest move to target whose lateral acceleration stays below max_accel.
    static LateralProfile within(const LateralState& from, float32 target, float32 max_accel,
                                 float32 min_duration, float32 max_duration) {
        for (float32 T = min_duration; T < max_duration; T += 0.25f) {
            const LateralProfile profile(from, target, T);
            if (profile.peakAccel() <= max_accel) return profile;
        }
        return LateralProfile(from, target, max_duration);
    }

    LateralState at(float32 t) const {
        if (t >= duration_) return { target_, 0.0f, 0.0f, 0.0f };
        t = std::max(t, 0.0f);
        return { c0_ + t * (c1_ + t * (c2_ + t * (c3_ + t * (c4_ + t * c5_)))),
                 c1_ + t * (2.0f * c2_ + t * (3.0f * c3_ + t * (4.0f * c4_ + t * 5.0f * c5_))),
                 2.0f * c2_ + t * (6.0f * c3_ + t * (12.0f * c4_ + t * 20.0f * c5_)),
                 6.0f * c3_ + t * (24.0f * c4_ + t * 60.0f * c5_) };
    }

    float32 peakAccel() const {
        float32 peak = 0.0f;
        for (int i = 1; i < 20; ++i) {
            peak = std::max(peak, std::abs(at(duration_ * static_cast<float32>(i) / 20.0f).a));
        }
        return peak;
    }

    float32 target()   const { return target_; }
    float32 duration() const { return duration_; }

private:
    float32 c0_ = 0.0f, c1_ = 0.0f, c2_ = 0.0f, c3_ = 0.0f, c4_ = 0.0f, c5_ = 0.0f;
    float32 target_   = 0.0f;
    float32 duration_ = 0.0f;
};

} // namespace adas::planning

#endif // ADAS_PLANNING_LATERAL_PROFILE_HPP
