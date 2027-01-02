/// What goes to the app in flat form: the packet for the screen, and what is kept between two drives.
#include "miles/offroad.hpp"
#include <algorithm>

namespace miles {
namespace {

constexpr double kUnknown = std::numeric_limits<double>::quiet_NaN();
constexpr float  kKind = 1;                         ///< Of the kept list
constexpr float  kKnowsHeading = 0.44f;             ///< As for the arrow: a direction less certain than 25 degrees is shown to nobody [rad]

double orUnknown(float v) { return std::isfinite(v) ? static_cast<double>(v) : kUnknown; }
bool within(float v, float most) { return std::isfinite(v) && std::fabs(v) <= most; }

} // namespace

void packOffRoad(const OffRoadState& s, double* out) {
    std::fill(out, out + OR_SIZE, kUnknown);
    out[OR_VERSION] = kOffRoadVersion;
    out[OR_TIME] = s.t;

    if (std::isfinite(s.tilt.sigma)) {
        out[OR_SIDE] = orUnknown(s.tilt.side);
        out[OR_NOSE] = orUnknown(s.tilt.nose);
        out[OR_TILT_SIGMA] = static_cast<double>(s.tilt.sigma);
    }
    out[OR_ZEROED] = s.tilt.zeroed;

    out[OR_SLAM_STATE] = static_cast<double>(s.slam_trusted ? s.pose.state : SlamState::OFF);
    out[OR_PIECE] = s.pose.piece;
    if (std::isfinite(s.speed_sigma)) {
        out[OR_SPEED] = orUnknown(s.speed);
        out[OR_SPEED_SIGMA] = static_cast<double>(s.speed_sigma);
    }
    out[OR_SIZE_SIGMA] = orUnknown(s.pose.size_sigma);
    out[OR_STANDING] = s.standing;
    out[OR_SLIDING] = s.pose.sliding;
    out[OR_POINTS] = s.pose.points;

    const WayState w = s.way.state;
    out[OR_WAY_STATE] = static_cast<double>(w);
    if ((w == WayState::ON_WAY || w == WayState::BESIDE) && std::isfinite(s.way.arrow_sigma)) {
        out[OR_ARROW] = orUnknown(s.way.arrow);
        if (s.way.bend != 0.0f) { out[OR_BEND] = orUnknown(s.way.bend); out[OR_BEND_IN] = orUnknown(s.way.bend_in); }
        out[OR_ASIDE] = orUnknown(s.way.aside);
    }
    out[OR_ARROW_SIGMA] = orUnknown(s.way.arrow_sigma);
    if (w != WayState::EMPTY) out[OR_LEFT] = orUnknown(s.way.left);
    out[OR_WAY_SIGMA] = orUnknown(s.way.sigma);
    out[OR_RECORDED] = s.recorded;
    out[OR_GOING_BACK] = s.going_back;

    out[OR_PLACE_KNOWN] = s.place.known;
    if (s.place.known) {
        out[OR_LAT] = s.place.lat;
        out[OR_LON] = s.place.lon;
        out[OR_ALTITUDE] = orUnknown(s.place.altitude);
        if (s.place.heading_sigma < kKnowsHeading) out[OR_HEADING] = orUnknown(s.place.heading);
        out[OR_PLACE_SIGMA] = orUnknown(s.place.sigma);
    }
    out[OR_ESTIMATED] = s.place.known ? s.place.estimated : s.way.estimated;

    if (s.climbed_known) out[OR_CLIMBED] = orUnknown(s.climbed);

    out[OR_PICTURES_PER_SECOND] = static_cast<double>(s.times.pictures_per_second);
    out[OR_SLAM_MS] = static_cast<double>(s.times.picture);
    out[OR_LOST] = s.times.lost;
    if (s.ground_ready) out[OR_GROUND_PER_SECOND] = static_cast<double>(s.ground_per_second);
}

void keepOffRoad(const SlamSetup& s, const TiltZero& z, float* out) {
    const float list[kOffRoadKept] = {kKind, s.clock_offset, s.turn.x, s.turn.y, s.turn.z, s.gyro_offset.x, s.gyro_offset.y, s.gyro_offset.z, s.accel_size,
                                      s.lens_height, s.lens_height_sigma, z.side, z.nose, z.yaw, z.set ? 1.0f : 0.0f};
    std::copy(list, list + kOffRoadKept, out);
}

bool takeOffRoad(const float* k, int count, SlamSetup& setup, TiltZero& zero) {
    if (!k || count != kOffRoadKept || k[0] != kKind) return false;
    const bool fine = within(k[1], 0.5f) && within(k[2], 0.35f) && within(k[3], 0.35f) && within(k[4], 0.35f) && within(k[5], 0.2f) && within(k[6], 0.2f) && within(k[7], 0.2f) && within(k[8], 1.2f) &&
                      k[8] > 0.8f && within(k[9], 6) && k[9] >= 0 && k[10] >= 0 /* infinite is allowed */ && within(k[11], 1.6f) && within(k[12], 1.6f) && within(k[13], 3.2f) && (k[14] == 0 || k[14] == 1);
    if (!fine) return false;
    setup.clock_offset = k[1];
    setup.turn = {k[2], k[3], k[4]};
    setup.gyro_offset = {k[5], k[6], k[7]};
    setup.accel_size = k[8];
    setup.lens_height = k[9];
    setup.lens_height_sigma = k[10];
    zero.side = k[11];
    zero.nose = k[12];
    zero.yaw = k[13];
    zero.set = k[14] == 1;
    return true;
}

} // namespace miles
