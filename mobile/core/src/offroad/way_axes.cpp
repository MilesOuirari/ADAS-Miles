#include "offroad/way_axes.hpp"

namespace miles::offroad {

bool WayAxes::fromMap(double lat, double lon, double heading, Here& h) const {
    if (!on_map.known) return false;
    double n, e;
    on_map.map.to(lat, lon, n, e);
    on_map.way.apply(n, e, h.x, h.y);
    h.heading = wrap(on_map.way.turn + heading);
    return true;
}

void WayAxes::setMap(double lat, double lon, double heading, const Here& h, double altitude) {
    on_map.map.begin(lat, lon);
    on_map.way = {wrap(h.heading - heading), h.x, h.y};
    on_map.known = true;
    on_map.altitude = static_cast<float>(altitude + h.down);
}

Here WayAxes::locate(const SlamPose& pose, const Here& last, double driven) const {
    Here h;
    h.driven = driven;
    h.estimated = !walk.fresh(pose.t);
    const bool slam = sized(pose) || (placed(pose) && !walk.fresh(pose.t));
    const GpsWalk::Place w = walk.at(pose.t);
    const MapPlace m = slam ? join.place(pose) : MapPlace();
    if (m.known && on_map.known && (!w.known || h.estimated || static_cast<double>(m.sigma) * kOneAxis <= 1.3 * walkSigma(w))) {
        fromMap(m.lat, m.lon, static_cast<double>(m.heading) + look, h);
        h.known = true;
        h.gps = static_cast<double>(m.sigma) * kOneAxis;
        h.heading_sigma = std::hypot(static_cast<double>(m.heading_sigma), lookSigma());
        h.down = std::isfinite(on_map.altitude) ? static_cast<double>(on_map.altitude - m.altitude) : 0;
    } else if (slam && !h.estimated && on_map.known && w.known) {
        byWalk(w, h);
    } else if (slam && tie.known) {
        tie.way.apply(pose.place[0], pose.place[1], h.x, h.y);
        h.heading = wrap(tie.way.turn + static_cast<double>(levelHeading(pose)) + look);
        h.down = pose.place[2] + tie.down;
        h.known = true;
        h.heading_sigma = std::hypot(static_cast<double>(pose.heading_sigma), tie.heading_sigma, lookSigma());
    } else if (!slam && w.known && on_map.known) {
        byWalk(w, h);
    }
    h.speed = slam ? std::hypot(static_cast<double>(pose.speed[0]), static_cast<double>(pose.speed[1])) : w.speed;
    if (!std::isfinite(h.x) || !std::isfinite(h.y) || !std::isfinite(h.heading) || !std::isfinite(h.heading_sigma)) h.known = false;
    if (!std::isfinite(h.speed)) h.speed = 0;
    h.lost_at = last.lost_at;
    h.lost = last.lost;
    return h;
}

void WayAxes::byWalk(const GpsWalk::Place& w, Here& h) const {
    double lat, lon;
    walk.map().from(w.north, w.east, lat, lon);
    fromMap(lat, lon, w.heading, h);
    h.known = true;
    h.alone = true;
    h.gps = walkSigma(w);
    h.heading_sigma = w.heading_sigma;
    h.down = w.has_altitude && std::isfinite(on_map.altitude) ? static_cast<double>(on_map.altitude) - w.altitude : 0;
}

MapPlace WayAxes::onMap(const SlamPose& pose, const Here& h) const {
    MapPlace r;
    if (!std::isfinite(pose.t)) return r;
    const GpsWalk::Place w = walk.at(pose.t);
    const bool fresh = walk.fresh(pose.t);
    if (placed(pose)) r = join.place(pose);
    if (r.known && (!w.known || !fresh || static_cast<double>(r.sigma) * kOneAxis <= 1.3 * walkSigma(w))) {
        r.heading = static_cast<float>(wrap(static_cast<double>(r.heading) + look));
        r.estimated = !fresh;
        return r;
    }
    r = MapPlace();
    if (w.known) {
        walk.map().from(w.north, w.east, r.lat, r.lon);
        r.altitude = static_cast<float>(w.altitude);
        r.heading = static_cast<float>(w.heading);
        r.heading_sigma = static_cast<float>(w.heading_sigma);
        r.sigma = static_cast<float>(walkSigma(w) / kOneAxis);
        r.known = true;
        r.estimated = !fresh;
    } else if (h.known && on_map.known) {           // from the way itself
        double n, e;
        on_map.way.back().apply(h.x, h.y, n, e);
        on_map.map.from(n, e, r.lat, r.lon);
        r.altitude = std::isfinite(on_map.altitude) ? on_map.altitude - static_cast<float>(h.down) : 0;
        r.heading = static_cast<float>(wrap(h.heading - on_map.way.turn));
        r.heading_sigma = static_cast<float>(h.heading_sigma);
        r.sigma = static_cast<float>(std::hypot(h.lost, 0.02 * h.driven, 5.0) / kOneAxis);
        r.known = true;
    }
    return r;
}

bool WayAxes::start(const SlamPose& pose) {
    const GpsWalk::Place w = walk.at(pose.t);
    const MapPlace m = placed(pose) ? join.place(pose) : MapPlace();
    Here zero;
    on_map = {};
    tie = {};
    if (sized(pose) || (placed(pose) && !walk.fresh(pose.t))) {       // the level axes, moved here
        tie.known = true;
        tie.piece = pose.piece;
        tie.way = {0, -pose.place[0], -pose.place[1]};
        tie.down = -pose.place[2];
        zero.heading = static_cast<double>(levelHeading(pose));
        if (m.known) setMap(m.lat, m.lon, static_cast<double>(m.heading), zero, static_cast<double>(m.altitude));
        return true;
    }
    if (!w.known || !walk.fresh(pose.t)) return false;
    double lat, lon;
    walk.map().from(w.north, w.east, lat, lon);
    setMap(lat, lon, 0, zero, w.has_altitude ? w.altitude : NAN);           // x is north
    return true;
}

void WayAxes::learnLook(const SlamPose& pose, double dt) {
    if (pose.state != SlamState::TRACKING || pose.sliding || !(std::fabs(pose.speed[0]) + std::fabs(pose.speed[1]) > 1)) return;
    const auto a = bodyAxes(pose);
    const double x = pose.speed[0] * a[0][0] + pose.speed[1] * a[1][0] + pose.speed[2] * a[2][0], y = pose.speed[0] * a[0][1] + pose.speed[1] * a[1][1] + pose.speed[2] * a[2][1];
    const double off = wrap(std::atan2(y, x) - static_cast<double>(levelHeading(pose)));
    if (std::fabs(off) > 1) return;             // backwards
    look += share(dt, look_known ? 20 : 2) * (off - look);
    look_known = true;
}

void WayAxes::tieTo(const SlamPose& pose, double x, double y, double down) {
    const double c = std::cos(tie.way.turn), s = std::sin(tie.way.turn);
    tie.way.x = x - (c * pose.place[0] - s * pose.place[1]);
    tie.way.y = y - (s * pose.place[0] + c * pose.place[1]);
    tie.down = down - pose.place[2];
    tie.known = true;
    tie.piece = pose.piece;
}

void WayAxes::retie(const SlamPose& pose, const Here& here) {
    if (!placed(pose) || here.estimated) return;
    tie.way.turn = wrap(here.heading - look - static_cast<double>(levelHeading(pose)));
    tieTo(pose, here.x, here.y, here.down);
    tie.heading_sigma = here.heading_sigma;
}

void WayAxes::turned() {
    walk.forgetHeading();
    join.reset();
    look = 0;
    look_known = false;
    if (tie.known) tie.heading_sigma = 45 * kDegree;
}

} // namespace miles::offroad
