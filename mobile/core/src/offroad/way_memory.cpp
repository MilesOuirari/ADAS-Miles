// Placeholder: lets everything link until the real file is there. Replace it completely.
#include "miles/way_back.hpp"
namespace miles {
struct WayMemory::Impl { bool back = false; };
WayMemory::WayMemory() : impl_(new Impl) {}
WayMemory::~WayMemory() = default;
bool WayMemory::open(const std::string&) { return false; }
void WayMemory::close(bool) {}
void WayMemory::add(const SlamPose&) {}
void WayMemory::gps(const GpsFix&, const SlamPose&) {}
void WayMemory::goBack(bool on) { impl_->back = on; }
bool WayMemory::goingBack() const { return impl_->back; }
WayGuide WayMemory::guide(const SlamPose&) { return {}; }
MapPlace WayMemory::onMap(const SlamPose&) const { return {}; }
std::shared_ptr<const WayLine> WayMemory::line() const { return std::make_shared<WayLine>(); }
double WayMemory::length() const { return 0; }
} // namespace miles
