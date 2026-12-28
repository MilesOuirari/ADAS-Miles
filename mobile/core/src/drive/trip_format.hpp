#ifndef MILES_DRIVE_TRIP_FORMAT_HPP
#define MILES_DRIVE_TRIP_FORMAT_HPP

/**
 * @file trip_format.hpp
 * @brief The trip file, described in docs/trip-format.md: chunks and their content.
 *
 * Decoding functions accept any bytes and return false when something is wrong.
 */

#include "miles/motion.hpp"
#include "miles/trip.hpp"
#include "miles/types.hpp"
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace miles {

using Bytes = std::vector<uint8_t>;

constexpr uint16_t kTripVersion    = 1;
constexpr uint16_t kTripAnonymous  = 1;          ///< Header flag: places and absolute time were removed
constexpr size_t   kTripHeaderSize = 16;
constexpr size_t   kChunkHeadSize  = 17;
constexpr uint32_t kChunkMaxSize   = 1u << 20;
constexpr int64_t  kChunkSpan      = 1500;       ///< A chunk is written after this time [ms]
constexpr int64_t  kStateStep      = 100;        ///< Between two stored states [ms]
constexpr int64_t  kImuStep        = 50;
constexpr int64_t  kPressureStep   = 500;
constexpr size_t   kMaxTracks      = 64;         ///< Per state
constexpr size_t   kMaxPerChunk    = 1000;       ///< States, or samples of one sensor

/// Readers skip types they do not know, so F and W did not need another version.
enum ChunkType : uint8_t { CHUNK_INFO = 'I', CHUNK_STATES = 'S', CHUNK_SENSORS = 'R', CHUNK_FACING = 'F', CHUNK_AROUND = 'W' };

struct ChunkHead {
    uint8_t  type = 0;
    uint32_t size = 0;             ///< Of the content [byte]
    uint32_t begin = 0, end = 0;   ///< First and last state [ms since the start of the trip]
    uint32_t crc = 0;
};

uint32_t crc32(const uint8_t* data, size_t size, uint32_t crc = 0);

Bytes tripHeader(uint16_t flags);
bool  readTripHeader(const uint8_t* data, uint16_t& flags);    ///< kTripHeaderSize bytes

void      appendChunk(Bytes& out, ChunkType type, uint32_t begin, uint32_t end, const Bytes& content);
ChunkHead readChunkHead(const uint8_t* data);                  ///< kChunkHeadSize bytes
uint32_t  chunkCrc(const uint8_t* head, const uint8_t* content, size_t size);

struct TimedMoment { int64_t ms = 0; AlertKind kind = AlertKind::NONE; };

/// Everything that happened in one time span; becomes up to three chunks.
/// Times inside are seconds since the start of the trip.
struct TripBlock {
    std::vector<TimedMoment> moments;
    std::vector<LiveState>   states;       ///< LiveState::t strictly increasing in whole milliseconds

    struct Imu { Time t = 0; Vec3 accel, gyro; };
    struct Pressure { Time t = 0; float hpa = 0; };
    std::vector<Imu>      imu;
    std::vector<GpsFix>   gps;
    std::vector<Pressure> pressure;

    bool sensors() const { return !imu.empty() || !gps.empty() || !pressure.empty(); }
    void clear();
};

Bytes encodeStates(const TripBlock& block);
Bytes encodeSensors(const TripBlock& block, int64_t begin);
Bytes encodeFacing(const TripBlock& block);              ///< Directions and boxes of the road users; empty if there are none

/// Only the moments, which stand at the beginning of a chunk of states and take up `used` bytes.
bool decodeMoments(const Bytes& content, const ChunkHead& head, std::vector<TimedMoment>& moments, size_t& used);
/// Fill in the members of `block` that the chunk contains.
bool decodeStates(const Bytes& content, const ChunkHead& head, TripBlock& block);
bool decodeSensors(const Bytes& content, const ChunkHead& head, TripBlock& block);
/// Adds them to the states, which must be there already. Leaves them alone if something is wrong.
bool decodeFacing(const Bytes& content, TripBlock& block);

/// Appends the chunks of a block. Nothing happens if it contains no state.
void appendBlock(Bytes& out, const TripBlock& block);

inline int64_t toMs(Time t) { return static_cast<int64_t>(t * 1000.0 + (t < 0 ? -0.5 : 0.5)); }

} // namespace miles

#endif
