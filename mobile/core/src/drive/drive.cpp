#include "miles/engine.hpp"
#include "miles/trip.hpp"
namespace miles {
struct Warner::Impl {};
Warner::Warner() = default;
Warner::~Warner() = default;
void Warner::configure(const WarningSettings&) {}
void Warner::reset() {}
void Warner::update(LiveState&) {}
struct TripWriter::Impl {};
TripWriter::TripWriter() = default;
TripWriter::~TripWriter() = default;
bool TripWriter::open(const std::string&, const std::string&) { return false; }
void TripWriter::state(const LiveState&) {}
void TripWriter::gps(const GpsFix&) {}
void TripWriter::imu(Time, const Vec3&, const Vec3&) {}
void TripWriter::pressure(Time, float) {}
bool TripWriter::close() { return false; }
bool TripWriter::failed() const { return false; }
struct TripReader::Impl {};
TripReader::TripReader() = default;
TripReader::~TripReader() = default;
bool TripReader::open(const std::string&) { return false; }
float TripReader::duration() const { return 0; }
std::string TripReader::info() const { return {}; }
bool TripReader::stateAt(Time, LiveState&) { return false; }
std::vector<TripReader::Moment> TripReader::moments() const { return {}; }
bool TripReader::exportCopy(const std::string&, const std::string&, bool, float, float) { return false; }
struct Engine::Impl {};
Engine::Engine() = default;
Engine::~Engine() = default;
bool Engine::start(const EngineConfig&) { return false; }
void Engine::configure(const VehicleShape&, const WarningSettings&) {}
void Engine::setTier(int) {}
void Engine::imu(Time, const Vec3&, const Vec3&) {}
void Engine::gps(const GpsFix&) {}
void Engine::pressure(Time, float) {}
void Engine::picture(const Picture&) {}
bool Engine::stateAt(Time, LiveState&) { return false; }
CameraPose Engine::pose() const { return {}; }
void Engine::restorePose(const CameraPose&) {}
void Engine::recalibrate() {}
bool Engine::startTrip(const std::string&, const std::string&) { return false; }
bool Engine::stopTrip() { return false; }
} // namespace miles
