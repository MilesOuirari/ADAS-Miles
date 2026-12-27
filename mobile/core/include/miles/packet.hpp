#ifndef MILES_PACKET_HPP
#define MILES_PACKET_HPP

/**
 * @file packet.hpp
 * @brief Flat form of LiveState for the app. The order is mirrored in
 *        LivePacket.kt; test_packet and LivePacketTest check both sides.
 */

#include "miles/types.hpp"

namespace miles {

enum PacketField : int {
    PK_VERSION, PK_TIME, PK_DEMO,
    PK_SPEED, PK_SPEED_SIGMA, PK_ACCEL, PK_LATERAL, PK_YAW_RATE, PK_SLOPE, PK_SLOPE_VALID,
    PK_GPS_OK, PK_LAT, PK_LON, PK_ALTITUDE, PK_HEADING, PK_GPS_ACCURACY,
    PK_POSE_PITCH, PK_POSE_YAW, PK_POSE_ROLL, PK_POSE_HEIGHT, PK_POSE_PROGRESS, PK_POSE_VALID,
    PK_LANE_VALID, PK_LANE_OFFSET, PK_LANE_WIDTH, PK_CURVATURE,
    PK_LIMIT, PK_LIMIT_CONFIDENCE, PK_LIMIT_WET,
    PK_SIGHT, PK_SIGHT_REASON,
    PK_ALERT_KIND, PK_ALERT_LEVEL, PK_ALERT_SERIAL, PK_ALERT_TRACK,
    PK_LEAD_ID, PK_LEAD_DISTANCE, PK_LEAD_SPEED, PK_LEAD_TTC, PK_HEADWAY, PK_LEAD_RELIABLE,
    PK_FPS, PK_LATENCY, PK_TIER,
    PK_TRACK_COUNT,
    PK_HEAD_SIZE
};
/// Per road user: id, class, x, y, relative speed, reliable, in path, box x0 y0 x1 y1
/// (box as a share of the picture size).
enum TrackField : int { TF_ID, TF_CLASS, TF_X, TF_Y, TF_VX, TF_RELIABLE, TF_IN_PATH, TF_X0, TF_Y0, TF_X1, TF_Y1, TF_SIZE };

constexpr int kPacketVersion = 1;
constexpr int kPacketTracks  = 24;
constexpr int kPacketSize    = PK_HEAD_SIZE + kPacketTracks * TF_SIZE;

/// Fills `out` (kPacketSize doubles). Unknown and infinite values become NaN.
void pack(const LiveState& s, int picture_width, int picture_height, double* out);

} // namespace miles

#endif
