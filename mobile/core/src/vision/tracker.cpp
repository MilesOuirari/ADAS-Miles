#include "miles/tracker.hpp"
namespace miles {
struct Tracker::Impl {};
Tracker::Tracker(const VehicleShape&) {}
Tracker::~Tracker() = default;
void Tracker::setOwnCar(const VehicleShape&) {}
void Tracker::reset() {}
void Tracker::update(Time, const Intrinsics&, const CameraPose&, const EgoMotion&, const LaneState&, const std::vector<Detection>&) {}
std::vector<Track> Tracker::tracks(Time) const { return {}; }
uint32_t Tracker::leadId() const { return 0; }
} // namespace miles
