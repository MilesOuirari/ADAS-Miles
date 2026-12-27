#include "miles/detector.hpp"
namespace miles {
struct Detector::Impl {};
Detector::Detector() = default;
Detector::~Detector() = default;
bool Detector::load(const std::string&, int) { return false; }
bool Detector::loaded() const { return false; }
std::vector<Detection> Detector::run(const Image&, const Box&) { return {}; }
Box Detector::roadCrop(const Intrinsics&, const CameraPose&, float) { return {}; }
} // namespace miles
