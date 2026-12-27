#include "miles/road.hpp"
namespace miles {
struct SightCheck::Impl {};
SightCheck::SightCheck() = default;
SightCheck::~SightCheck() = default;
void SightCheck::reset() {}
Visibility SightCheck::update(const Image&, const EgoMotion&) { return {}; }
} // namespace miles
