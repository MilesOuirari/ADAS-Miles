// Placeholder: lets everything link until the real file is there. Replace it completely.
#include "slam/front_end.hpp"
namespace miles::slam {
bool halve(const Picture&, HalfPicture&) { return false; }
struct FrontEnd::Impl { Tracks none; };
FrontEnd::FrontEnd() : impl_(new Impl) {}
FrontEnd::~FrontEnd() = default;
void FrontEnd::reset() {}
void FrontEnd::setTier(int) {}
const Tracks& FrontEnd::next(const HalfPicture& p, const Turn3&) { impl_->none.t = p.t; return impl_->none; }
float FrontEnd::trackMs() const { return 0; }
float FrontEnd::cornersMs() const { return 0; }
} // namespace miles::slam
