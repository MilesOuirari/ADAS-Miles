#ifndef ADAS_RENDER_HUD_MOTION_HPP
#define ADAS_RENDER_HUD_MOTION_HPP

/**
 * @file Motion.hpp
 * @brief Small helpers that make values change without jumping or flickering.
 */

#include "core/TypeDefs.hpp"

#include <algorithm>
#include <cmath>

namespace adas::render::hud {

inline float32 smoothstep(float32 edge0, float32 edge1, float32 x) {
    const float32 t = std::clamp((x - edge0) / (edge1 - edge0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

/// Moves `value` towards `target` at a constant rate: a full 0→1 change takes
/// `duration` seconds, a duration of 0 jumps.
inline void ramp(float32& value, float32 target, float32 dt, float32 duration) {
    const float32 step = duration > 0.0f ? dt / duration : 1.0f;
    value += std::clamp(target - value, -step, step);
}

/// Exponential approach with time constant `tau`, independent of the frame rate.
inline void ease(float32& value, float32 target, float32 dt, float32 tau) {
    value += (target - value) * (1.0f - std::exp(-dt / tau));
}

/// A measured value rounded for display. The small hysteresis keeps the last
/// digit from flickering; the error never exceeds 0.6 of one unit.
class SteadyNumber {
public:
    int update(float32 value, boolean snap) {
        if (snap || std::abs(value - static_cast<float32>(shown_)) > 0.6f) {
            shown_ = static_cast<int>(std::lround(value));
        }
        return shown_;
    }
    int value() const { return shown_; }

private:
    int shown_ = 0;
};

/// Switches on beyond `on` and off again beyond `off`; `off` < `on` for "too
/// much", `off` > `on` for "too little". `reset` forgets the previous state.
class Threshold {
public:
    boolean update(float32 value, float32 on, float32 off, boolean reset) {
        const boolean high = on > off;
        if (high ? value > on : value < on)                    active_ = true;
        else if (reset || (high ? value < off : value > off))  active_ = false;
        return active_;
    }

private:
    boolean active_ = false;
};

} // namespace adas::render::hud

#endif // ADAS_RENDER_HUD_MOTION_HPP
