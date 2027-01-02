// Placeholder: lets everything link until the real file is there. Replace it completely.
#include "miles/way_back.hpp"
namespace miles {
struct PlaceJoin::Impl {};
PlaceJoin::PlaceJoin() : impl_(new Impl) {}
PlaceJoin::~PlaceJoin() = default;
void PlaceJoin::add(const GpsFix&, const SlamPose&) {}
MapPlace PlaceJoin::place(const SlamPose&) const { return {}; }
bool PlaceJoin::level(double, double, double&, double&) const { return false; }
void PlaceJoin::reset() {}
} // namespace miles
