#include "miles/packet.hpp"
#include <algorithm>
#include <cmath>
#include <limits>

namespace miles {
namespace {
double known(double v) { return std::isfinite(v) ? v : std::numeric_limits<double>::quiet_NaN(); }
} // namespace

void pack(const LiveState& s, const Overlay& over, int picture_width, int picture_height, double* out) {
    const double none = std::numeric_limits<double>::quiet_NaN();
    std::fill(out, out + kPacketSize, 0.0);
    out[PK_VERSION] = kPacketVersion;
    out[PK_TIME] = s.t;
    out[PK_DEMO] = s.demo;
    const EgoMotion& e = s.ego;
    out[PK_SPEED] = std::isfinite(e.speed_sigma) ? known(e.speed) : none;
    out[PK_SPEED_SIGMA] = known(e.speed_sigma);
    out[PK_ACCEL] = known(e.accel);
    out[PK_LATERAL] = known(e.lateral);
    out[PK_YAW_RATE] = known(e.yaw_rate);
    out[PK_SLOPE] = e.slope_valid ? known(e.slope) : none;
    out[PK_SLOPE_VALID] = e.slope_valid;
    out[PK_GPS_OK] = e.gps_ok;
    out[PK_LAT] = e.gps_ok ? known(e.lat) : none;
    out[PK_LON] = e.gps_ok ? known(e.lon) : none;
    out[PK_ALTITUDE] = known(e.altitude);
    out[PK_HEADING] = known(e.heading);
    out[PK_GPS_ACCURACY] = known(e.gps_accuracy);
    out[PK_POSE_PITCH] = s.pose.pitch;
    out[PK_POSE_YAW] = s.pose.yaw;
    out[PK_POSE_ROLL] = s.pose.roll;
    out[PK_POSE_HEIGHT] = s.pose.height;
    out[PK_POSE_PROGRESS] = s.pose.progress;
    out[PK_POSE_VALID] = s.pose.valid;
    out[PK_LANE_VALID] = s.lanes.valid;
    out[PK_LANE_OFFSET] = s.lanes.valid ? -0.5 * (s.lanes.left.c0 + s.lanes.right.c0) : none;
    out[PK_LANE_WIDTH] = s.lanes.width > 0 ? s.lanes.width : none;
    out[PK_CURVATURE] = known(s.lanes.curvature);
    out[PK_LIMIT] = s.limit.kmh;
    out[PK_LIMIT_CONFIDENCE] = s.limit.confidence;
    out[PK_LIMIT_WET] = s.limit.wet_only;
    out[PK_SIGHT] = static_cast<double>(s.view.sight);
    out[PK_SIGHT_REASON] = static_cast<double>(s.view.reason);
    out[PK_ALERT_KIND] = static_cast<double>(s.alert.kind);
    out[PK_ALERT_LEVEL] = static_cast<double>(s.alert.level);
    out[PK_ALERT_SERIAL] = s.alert.serial;
    out[PK_ALERT_TRACK] = s.alert.track;
    const Track* lead = s.lead();
    out[PK_LEAD_ID] = lead ? lead->id : 0;
    out[PK_LEAD_DISTANCE] = lead ? known(lead->x) : none;
    out[PK_LEAD_SPEED] = lead ? known(lead->vx) : none;
    out[PK_LEAD_TTC] = lead ? known(lead->ttc) : none;
    out[PK_LEAD_RELIABLE] = lead && lead->reliable;
    out[PK_HEADWAY] = known(s.headway);
    out[PK_FPS] = s.perf.vision_fps;
    out[PK_LATENCY] = s.perf.latency_ms;
    out[PK_TIER] = s.perf.tier;
    const int n = std::min<int>(kPacketTracks, static_cast<int>(s.tracks.size()));
    out[PK_TRACK_COUNT] = n;
    const double w = std::max(1, picture_width), h = std::max(1, picture_height);
    for (int i = 0; i < n; ++i) {
        const Track& o = s.tracks[static_cast<size_t>(i)];
        double* f = out + PK_HEAD_SIZE + i * TF_SIZE;
        f[TF_ID] = o.id;
        f[TF_CLASS] = static_cast<double>(o.cls);
        f[TF_X] = o.x;
        f[TF_Y] = o.y;
        f[TF_VX] = o.vx;
        f[TF_RELIABLE] = o.reliable;
        f[TF_IN_PATH] = o.in_path;
        f[TF_X0] = o.box.x0 / w;
        f[TF_Y0] = o.box.y0 / h;
        f[TF_X1] = o.box.x1 / w;
        f[TF_Y1] = o.box.y1 / h;
        f[TF_HEADING] = std::isfinite(o.heading_sigma) ? known(o.heading) : none;
        const Overlay::Body body = static_cast<size_t>(i) < over.bodies.size() ? over.bodies[static_cast<size_t>(i)] : Overlay::Body();
        f[TF_SURE] = body.sure;
        const auto put = [&](int field, const Overlay::Spot& p) { f[field] = body.solid ? known(p.u) : none; f[field + 1] = body.solid ? known(p.v) : none; };
        for (int k = 0; k < 8; ++k) put(TF_CORNERS + 2 * k, body.corners[k]);
        for (int k = 0; k < 2; ++k) put(TF_ARROW + 2 * k, body.arrow[k]);
    }
    const int lights = std::min<int>(kPacketLights, static_cast<int>(over.lights.size()));
    out[PK_LIGHT_COUNT] = lights;
    for (int i = 0; i < lights; ++i) {
        const Overlay::Light& l = over.lights[static_cast<size_t>(i)];
        double* f = out + kPacketLightsAt + i * LF_SIZE;
        f[LF_X0] = known(l.box.x0); f[LF_Y0] = known(l.box.y0); f[LF_X1] = known(l.box.x1); f[LF_Y1] = known(l.box.y1);
        f[LF_COLOUR] = static_cast<double>(l.colour);
        f[LF_OURS] = l.ours;
        f[LF_SURE] = l.sure;
    }
    for (int side = 0; side < 2; ++side) {
        const std::vector<Overlay::Edge>& e = side ? over.right : over.left;
        const int points = std::min<int>(kPacketEdge, static_cast<int>(e.size()));
        out[side ? PK_RIGHT_COUNT : PK_LEFT_COUNT] = points;
        for (int i = 0; i < points; ++i) {
            const Overlay::Edge& p = e[static_cast<size_t>(i)];
            double* f = out + kPacketEdgesAt + (side * kPacketEdge + i) * EF_SIZE;
            f[EF_U] = known(p.at.u); f[EF_V] = known(p.at.v); f[EF_SURE] = known(p.sure); f[EF_OPEN] = p.open;
        }
    }
}

} // namespace miles
