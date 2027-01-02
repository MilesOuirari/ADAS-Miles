#ifndef MILES_JNI_OFFROAD_ARRAYS_HPP
#define MILES_JNI_OFFROAD_ARRAYS_HPP

/// @file offroad_arrays.hpp
/// @brief Way, ground and pose of the off-road mode as plain lists for Kotlin. Mirrored in OffRoadPacket.kt.

#include "miles/offroad.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

namespace miles::jni {

constexpr size_t kLineHead = 7, kLinePoint = 4;              ///< Numbers before the points, and for each of them
constexpr size_t kLineMost = 2000;                           ///< More points than a screen can show apart
constexpr uint32_t kLineVersions = 1u << 24;                 ///< A float counts exactly up to here
enum LineFlag : int { LINE_ESTIMATED = 1, LINE_GAP = 2, LINE_HOME = 4 };      ///< HOME: leads back to the start, only while going back

/**
 * version, north known, north, car x, car y, car heading (not a number = not known), number of points; then x, y, sigma, flags of each.
 * If Kotlin has the points of this version already, the number is -1 and only the car has moved.
 */
inline std::vector<float> wayNumbers(const WayLine& line, int known) {
    const uint32_t version = line.version % kLineVersions;
    const size_t n = line.points.size(), step = std::max<size_t>(1, (n + kLineMost - 3) / (kLineMost - 1));
    const size_t kept = n == 0 ? 0 : (n - 1 + step - 1) / step + 1;
    const bool   same = known >= 0 && static_cast<uint32_t>(known) == version;
    std::vector<float> out{static_cast<float>(version), line.north_known ? 1.0f : 0.0f, line.north, line.car_x, line.car_y, line.car_heading,
                           same ? -1.0f : static_cast<float>(kept)};
    if (same) return out;
    out.reserve(kLineHead + kept * kLinePoint);
    std::vector<bool> home(n, false);
    for (const uint32_t i : line.home) if (i < n) home[i] = true;
    size_t next = 0;
    for (size_t k = 0; k < kept; ++k) {
        // A long way is thinned out. Whatever was true between two points that stay is said about the second.
        const size_t at = std::min(k * step, n - 1);
        float sigma = 0;
        int   flags = 0;
        for (; next <= at; ++next) {
            const WayPoint& p = line.points[next];
            sigma = std::max(sigma, p.sigma);
            flags |= (p.estimated ? LINE_ESTIMATED : 0) | (p.gap ? LINE_GAP : 0) | (home[next] ? LINE_HOME : 0);
        }
        const WayPoint& p = line.points[at];
        for (const float v : {p.x, p.y, sigma, static_cast<float>(flags)}) out.push_back(v);
    }
    return out;
}

/// columns, rows, edge of a cell in centimetres, 0; then kind, steep and hidden of all cells. Empty = nothing to show.
inline std::vector<uint8_t> groundBytes(const TerrainView& v) {
    const size_t n = v.columns > 0 && v.rows > 0 ? static_cast<size_t>(v.columns) * static_cast<size_t>(v.rows) : 0;
    if (n == 0 || v.columns > 255 || v.rows > 255 || !(v.cell > 0 && v.cell < 2.5f) || v.kind.size() != n || v.steep.size() != n || v.hidden.size() != n) return {};
    std::vector<uint8_t> out{static_cast<uint8_t>(v.columns), static_cast<uint8_t>(v.rows), static_cast<uint8_t>(100 * v.cell + 0.5f), 0};
    out.reserve(4 + 3 * n);
    for (const auto* part : {&v.kind, &v.steep, &v.hidden}) out.insert(out.end(), part->begin(), part->end());
    return out;
}

/// In the order of the columns in slam.csv, see OffRoadRecorder.kt: t, state, piece, place, turn, speed, sigma of place, heading and size.
constexpr size_t kSlamRow = 16;
inline std::array<double, kSlamRow> slamRow(const SlamPose& p) {
    return {p.t, static_cast<double>(p.state), static_cast<double>(p.piece), p.place[0], p.place[1], p.place[2], p.turn[0], p.turn[1], p.turn[2], p.turn[3],
            p.speed[0], p.speed[1], p.speed[2], p.place_sigma, p.heading_sigma, p.size_sigma};
}

} // namespace miles::jni

#endif
