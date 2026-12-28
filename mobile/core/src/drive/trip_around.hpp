#ifndef MILES_DRIVE_TRIP_AROUND_HPP
#define MILES_DRIVE_TRIP_AROUND_HPP

/**
 * @file trip_around.hpp
 * @brief The street around in a trip file: chunks of type W, see docs/trip-format.md.
 *
 * What stands beside the road does not move, only we do. So everything is stored in axes that lie still on the
 * road (Surroundings::axes), and from one shot to the next almost nothing changes.
 */

#include "miles/surroundings.hpp"
#include "trip_format.hpp"
#include <memory>
#include <vector>

namespace miles {

constexpr int64_t kAroundStep = 1000;      ///< Between two shots [ms]
constexpr int64_t kAroundSoon = 200;       ///< The same when a traffic light has changed: a shot without the ground [ms]
constexpr int64_t kAroundSpan = 10000;     ///< Of one chunk [ms]
constexpr size_t  kMaxShots   = 60;        ///< Per chunk, without the one that only holds a place
constexpr int64_t kAroundKept = 2000;      ///< A shot is shown this long if no other one follows [ms]

/// The street at one moment, `around` as the car saw it then.
struct AroundShot {
    int64_t ms = 0;                        ///< Since the start of the trip
    float   speed = 0, yaw_rate = 0;       ///< Of the own car
    bool    same_ground = false;           ///< The ground did not change since the shot before
    bool    only_place = false;            ///< Nothing else either: tells where the car is when the next chunk begins
    std::shared_ptr<const Surroundings> around;
};

/// All shots must have the same axes and increasing times.
Bytes encodeAround(const std::vector<AroundShot>& shots);

/// Writes the shots between two times once more, their times counted from `begin` on. False if there is none or the chunk is damaged.
bool copyAround(const Bytes& content, const ChunkHead& head, int64_t begin, int64_t end, Bytes& out, uint32_t& first, uint32_t& last);

/// The street of `shot` seen from where the car was at the time `t`: on the way to the next shot, or, without one, as
/// far as `speed` and `yaw_rate` at that time tell.
std::shared_ptr<const Surroundings> seenLater(const AroundShot& shot, const AroundShot* next, Time t, float speed, float yaw_rate);

/// Decodes a chunk shot by shot, as far as needed. Accepts any bytes.
class AroundPlayer {
public:
    AroundPlayer();
    ~AroundPlayer();
    void open(Bytes content, const ChunkHead& head);
    void close();
    /// The last shot at or before `ms`; null if there is none or the chunk is damaged.
    const AroundShot* at(int64_t ms);
    /// The one after that, null if it is in another chunk.
    const AroundShot* following() const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace miles

#endif
