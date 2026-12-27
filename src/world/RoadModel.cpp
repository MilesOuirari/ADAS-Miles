#include "world/RoadModel.hpp"
#include <algorithm>
#include <cmath>

namespace adas {

namespace {
constexpr float32 kTwoPi          = 6.28318531f;
constexpr float32 kCurvatureScale = 0.02f;    // 1/m per unit of curve_intensity
constexpr float32 kWaveLong       = 620.0f;   // [m]
constexpr float32 kWaveShort      = 270.0f;   // [m]
constexpr float32 kStraightUntil  = 60.0f;    // [m]
constexpr float32 kFullCurveAt    = 220.0f;   // [m]
} // namespace

void RoadModel::reset(float32 curve_intensity, uint32 seed) {
    peak_curvature_ = kCurvatureScale * curve_intensity;
    phase_          = kTwoPi * static_cast<float32>((seed * 2654435761u) >> 16) / 65536.0f;

    // Everything behind the start line is straight, so the window can start there directly.
    window_.count      = 1;
    window_.samples[0] = { -kBehind, 0.0f, -kBehind, 0.0f, 0.0f };
    while (window_.count < kMaxRoadSamples) append();
}

float32 RoadModel::curvatureAt(float32 s) const {
    const float32 t    = std::clamp((s - kStraightUntil) / (kFullCurveAt - kStraightUntil), 0.0f, 1.0f);
    const float32 ramp = t * t * (3.0f - 2.0f * t);
    return peak_curvature_ * ramp * (0.7f * std::sin(kTwoPi * s / kWaveLong + phase_) +
                                     0.3f * std::sin(kTwoPi * s / kWaveShort + 2.0f * phase_));
}

void RoadModel::append() {
    const RoadSample& a = window_.samples[window_.count - 1];
    RoadSample b;
    b.s         = a.s + kRoadSampleStep;
    b.curvature = curvatureAt(b.s);
    b.heading   = a.heading + 0.5f * (a.curvature + b.curvature) * kRoadSampleStep;
    const float32 mid = 0.5f * (a.heading + b.heading);
    b.x = a.x + std::sin(mid) * kRoadSampleStep;
    b.y = a.y + std::cos(mid) * kRoadSampleStep;
    window_.samples[window_.count++] = b;
}

void RoadModel::update(float32 ego_s) {
    const float32 ahead = (ego_s - kBehind) - window_.samples[0].s;
    if (ahead < kRoadSampleStep) return;
    const size_t drop = std::min(static_cast<size_t>(ahead / kRoadSampleStep), window_.count - 1);
    std::move(window_.samples.begin() + static_cast<std::ptrdiff_t>(drop),
              window_.samples.begin() + static_cast<std::ptrdiff_t>(window_.count),
              window_.samples.begin());
    window_.count -= drop;
    while (window_.count < kMaxRoadSamples) append();
}

} // namespace adas
