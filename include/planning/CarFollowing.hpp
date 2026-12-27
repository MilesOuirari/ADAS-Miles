#ifndef ADAS_PLANNING_CAR_FOLLOWING_HPP
#define ADAS_PLANNING_CAR_FOLLOWING_HPP

/**
 * @file CarFollowing.hpp
 * @brief Longitudinal laws. Every function answers one question: how hard may
 *        (or must) we accelerate because of this one constraint?
 *
 * All gaps are bumper to bumper.
 */

#include "core/TypeDefs.hpp"
#include <algorithm>
#include <cmath>

namespace adas::planning {

constexpr float32 kStandstillGap  = 3.5f;    ///< [m]
constexpr float32 kTimeGap        = 1.5f;    ///< On top of the standstill gap [s]
constexpr float32 kComfortDecel   = 2.0f;    ///< What a planned slow-down aims for [m/s²]
constexpr float32 kMaxFollowDecel = 3.5f;    ///< Upper end of the comfort law [m/s²]

/// Strong from standstill, calmer at speed.
inline float32 comfortAccel(float32 v) {
    return std::clamp(2.0f - 0.025f * v, 1.2f, 2.0f);
}

/**
 * @brief Constant deceleration needed to never get closer than `gap` to a lead.
 *
 * A braking lead is assumed to keep braking until it stands. `delay` is the time
 * until our own brakes bite.
 */
inline float32 requiredDecel(float32 gap, float32 v, float32 v_lead, float32 a_lead, float32 delay) {
    const float32 dv     = v - v_lead;
    const float32 b_lead = std::max(0.0f, -a_lead);
    if (dv <= 0.0f && b_lead < 0.3f) return 0.0f;

    // What is left of the gap once we react
    const float32 lost = std::max(dv, 0.0f) * delay + 0.5f * b_lead * delay * delay;
    const float32 g    = std::max(gap - lost, 0.3f);

    if (b_lead < 0.3f) return dv * dv / (2.0f * g);

    // Speeds match while the lead is still rolling ...
    if (dv > 0.0f && 2.0f * g / dv <= v_lead / b_lead) return b_lead + dv * dv / (2.0f * g);
    // ... or the lead stands first and its stopping distance is ours to use as well.
    return v * v / (2.0f * (g + v_lead * v_lead / (2.0f * b_lead)));
}

/**
 * @brief Stop with the front bumper at a fixed point `dist` ahead.
 *
 * Tracks a speed profile: constant comfortable deceleration, fading over the last
 * metres to a gentle rest value, so the vehicle neither creeps nor jerks to a halt.
 */
inline float32 stopAccel(float32 v, float32 dist, float32 max_decel) {
    constexpr float32 kRestDecel = 1.0f;    // [m/s²] at the very end
    constexpr float32 kTrack     = 1.2f;    // [1/s] speed error feedback
    // Between the two constant phases the reference speed falls linearly with the
    // distance x (1 per second), which makes the deceleration equal to x as well.
    constexpr float32 kShift     = 0.5f * kRestDecel;

    if (dist <= 0.0f) return v > 0.0f ? -std::min(max_decel, kRestDecel + 1.5f * v) : 0.0f;

    const float32 x = dist + kShift;
    float32 v_ref, slope;
    if (x < kRestDecel) {
        v_ref = std::max(std::sqrt(2.0f * kRestDecel * dist), 0.1f);
        slope = kRestDecel / v_ref;
    } else if (x < kComfortDecel) {
        v_ref = x;
        slope = 1.0f;
    } else {
        v_ref = std::sqrt(kComfortDecel * kComfortDecel + 2.0f * kComfortDecel * (x - kComfortDecel));
        slope = kComfortDecel / v_ref;
    }
    const float32 error = v_ref - v;
    if (error >= 0.0f) return std::max(-slope * v + kTrack * error, -max_decel);

    // Too fast for the profile: the steeper parabola that still ends at the same
    // point, plus a little to get back to the nominal one.
    return std::max(-slope * v * v / v_ref - std::min(-kTrack * error, 0.3f), -max_decel);
}

/**
 * @brief Adaptive cruise law behind a lead vehicle.
 *
 * Improved Intelligent Driver Model for the steady state, tempered with the
 * constant-acceleration heuristic (Kesting, Treiber, Helbing 2010): a lead that
 * cuts in with a short gap but no speed difference opens a gap gently instead of
 * triggering a hard brake. A kinematic term brings the reaction to a braking lead
 * forward to the moment it brakes rather than when the gap has already shrunk.
 *
 * @param a_free Acceleration the open road would allow (may be negative).
 */
inline float32 followAccel(float32 v, float32 a_free, float32 gap, float32 v_lead, float32 a_lead) {
    constexpr float32 kGapOpening = 1.0f;   // [m/s²] spent on restoring the gap alone

    const float32 a  = comfortAccel(v);
    const float32 dv = v - v_lead;
    const float32 g  = std::max(gap, 0.3f);

    const float32 desired = kStandstillGap +
        std::max(0.0f, v * kTimeGap + v * dv / (2.0f * std::sqrt(a * kComfortDecel)));
    const float32 z = desired / g;

    float32 idm;
    if (z >= 1.0f)            idm = std::min(a_free, 0.0f) + a * (1.0f - z * z);
    else if (a_free > 0.01f)  idm = a_free * (1.0f - std::pow(z, 2.0f * a / a_free));
    else                      idm = a_free;

    const float32 a_l = std::min(a_lead, a);
    float32 cah;
    if (v_lead * dv < -2.0f * g * a_l) {
        cah = v * v * a_l / std::max(v_lead * v_lead - 2.0f * g * a_l, 1.0e-3f);
    } else {
        cah = a_l - (dv > 0.0f ? dv * dv / (2.0f * g) : 0.0f);
    }
    float32 accel = idm >= cah ? idm : cah + kGapOpening * std::tanh((idm - cah) / kGapOpening);

    // Ease off the throttle as soon as the situation starts to require braking,
    // brake as required once it clearly does.
    constexpr float32 kNotice = 0.6f, kAct = 1.6f;   // [m/s²]
    const float32 needed = requiredDecel(gap - (kStandstillGap - 0.5f), v, v_lead, a_lead, 0.0f);
    if (needed > kAct)         accel = std::min(accel, -needed);
    else if (needed > kNotice) accel = std::min(accel, a - (a + kAct) * (needed - kNotice) / (kAct - kNotice));

    // Behind a standing vehicle the model would creep up for ever. Stop at a point instead.
    const float32 standing = std::clamp(1.0f - 0.5f * v_lead, 0.0f, 1.0f);
    if (standing > 0.0f) {
        const float32 stop = std::min(a_free, stopAccel(v, gap - kStandstillGap, kMaxFollowDecel));
        accel += standing * (stop - accel);
    }

    // Bumper almost alongside: open up without waiting for a speed difference
    if (gap < 2.0f && v > 2.0f) accel = std::min(accel, -2.5f * (1.0f - std::max(gap, 0.0f) / 2.0f));

    return std::max(accel, -kMaxFollowDecel);
}

/// Changes an acceleration request the way a careful foot would: gently for
/// comfort requests, quickly when the situation asks for real braking.
inline float32 limitJerk(float32 previous, float32 request, float32 dt) {
    const float32 urgency = std::clamp((-request - 2.0f) / 1.5f, 0.0f, 1.0f);
    const float32 down    = 2.5f + urgency * urgency * 9.5f;
    const float32 up      = previous < -kMaxFollowDecel ? 15.0f : previous < -2.0f ? 6.0f : 2.5f;
    return std::clamp(request, previous - down * dt, previous + up * dt);
}

} // namespace adas::planning

#endif // ADAS_PLANNING_CAR_FOLLOWING_HPP
