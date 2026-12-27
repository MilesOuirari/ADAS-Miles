#include "miles/demo.hpp"
namespace miles {
struct DemoDrive::Impl {};
DemoDrive::DemoDrive(uint32_t) {}
DemoDrive::~DemoDrive() = default;
bool DemoDrive::stateAt(Time, LiveState&) { return false; }
} // namespace miles
