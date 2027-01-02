// Placeholder: lets everything link until the real file is there. Replace it completely.
#include "miles/terrain.hpp"
namespace miles {
struct GroundReader::Impl {};
GroundReader::GroundReader() : impl_(new Impl) {}
GroundReader::~GroundReader() = default;
bool GroundReader::load(const std::string&, int) { return false; }
bool GroundReader::loaded() const { return false; }
float GroundReader::milliseconds() const { return 0; }
Box GroundReader::area(const Intrinsics&, float) const { return {}; }
bool GroundReader::run(const Image&, const Box&, GroundLook&) { return false; }
} // namespace miles
