#include "miles/road.hpp"
namespace miles {
struct LaneFinder::Impl {};
LaneFinder::LaneFinder() = default;
LaneFinder::~LaneFinder() = default;
void LaneFinder::reset() {}
LaneState LaneFinder::update(const Image&, const CameraPose&, const EgoMotion&) { return {}; }
bool LaneFinder::vanishingPoint(float&, float&, float&) const { return false; }
struct Calibrator::Impl {};
Calibrator::Calibrator() = default;
Calibrator::~Calibrator() = default;
void Calibrator::reset() {}
void Calibrator::restore(const CameraPose&) {}
void Calibrator::update(const Image&, const LaneFinder&, const LaneState&, const EgoMotion&, const MotionFilter&) {}
CameraPose Calibrator::pose() const { return {}; }
} // namespace miles
