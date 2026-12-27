#include "miles/motion.hpp"
namespace miles {
struct MotionFilter::Impl {};
MotionFilter::MotionFilter() = default;
MotionFilter::~MotionFilter() = default;
void MotionFilter::reset() {}
void MotionFilter::pushImu(Time, const Vec3&, const Vec3&) {}
void MotionFilter::pushGps(const GpsFix&) {}
void MotionFilter::pushPressure(Time, float) {}
EgoMotion MotionFilter::at(Time t) const { EgoMotion e; e.t = t; return e; }
bool MotionFilter::mountAngles(float&, float&) const { return false; }
} // namespace miles
