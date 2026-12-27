#include "miles/signs.hpp"
namespace miles {
struct SignReader::Impl { std::vector<SignSighting> seen; };
SignReader::SignReader() : impl_(new Impl) {}
SignReader::~SignReader() = default;
bool SignReader::load(const std::string&, int) { return false; }
void SignReader::reset() {}
SpeedLimit SignReader::update(const Image&, const EgoMotion&, const CameraPose&) { return {}; }
const std::vector<SignSighting>& SignReader::sightings() const { return impl_->seen; }
} // namespace miles
