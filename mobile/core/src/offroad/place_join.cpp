#include "miles/way_back.hpp"
#include "offroad/vec.hpp"
#include <deque>

namespace miles {

using namespace offroad;

namespace {

constexpr double kWindow = 300;                     ///< Of the way: older pairs are dropped, the odometry drifts [m]
constexpr double kDrift = 0.015, kDriftAlone = 0.02;            ///< Share of the way: while joining, and without GPS
constexpr double kSpacing = 2;                      ///< Between two pairs [m]
constexpr double kKnown = 30;                       ///< Extent of the pairs that tells a direction [m]
constexpr size_t kFewest = 5;
constexpr double kHuber = 2;                        ///< [sigma]
constexpr double kGate = 4, kGateMetres = 15;       ///< A fix farther off than both is left out [sigma], [m]
constexpr double kSlow = 2;                         ///< Time constant: a change is nearly through after 5 s [s]
constexpr double kOld = 3;                          ///< [s]
constexpr double kSameError = 60;                   ///< The error of GPS stays for about this long: fixes within it count as one [s]

struct Pair {
    Time   t = 0;
    double x = 0, y = 0, down = 0;                  ///< Level axes [m]
    double north = 0, east = 0, up = 0;             ///< [m]
    double way = 0, sigma = 0;                      ///< [m], along one axis [m]
    bool   has_up = false;
};

} // namespace

struct PlaceJoin::Impl {
    MapMetres map;
    std::deque<Pair> pairs;
    Flat   shown;                                   ///< Level axes -> metres north and east, as it is used now
    double lift = 0;                                ///< Height above the sea of the origin of the level axes [m]
    bool   known = false, lift_known = false;
    bool   current = false;                         ///< From the piece that is running; else only dead reckoning ties it
    uint32_t piece = 0;
    bool   any_piece = false;
    Time   t = -1e18;                               ///< Of the last pose
    Time   last_good = -1e18;
    double way_good = 0, accuracy = 0;              ///< At the last good fix
    double sigma = 0, turn_sigma = 0, middle_x = 0, middle_y = 0;

    bool solve(double way, Flat& out) {
        double reach = 0;
        for (const Pair& p : pairs) reach = std::max(reach, std::hypot(p.x - pairs.back().x, p.y - pairs.back().y));
        if (pairs.size() < kFewest || reach < kKnown) return false;
        std::vector<double> weight(pairs.size()), robust(pairs.size(), 1.0);
        double sum = 0, spread = 0, good = 0, mx = 0, my = 0, mn = 0, me = 0;
        for (int round = 0; round < 8; ++round) {
            sum = mx = my = mn = me = 0;
            for (size_t i = 0; i < pairs.size(); ++i) {
                const Pair& p = pairs[i];
                weight[i] = robust[i] / (sq(p.sigma) + sq(kDrift * (way - p.way)));
                sum += weight[i];
                mx += weight[i] * p.x; my += weight[i] * p.y; mn += weight[i] * p.north; me += weight[i] * p.east;
            }
            mx /= sum; my /= sum; mn /= sum; me /= sum;
            double c = 0, s = 0;
            spread = 0;
            for (size_t i = 0; i < pairs.size(); ++i) {
                const double x = pairs[i].x - mx, y = pairs[i].y - my, n = pairs[i].north - mn, e = pairs[i].east - me;
                c += weight[i] * (x * n + y * e);
                s += weight[i] * (x * e - y * n);
                spread += weight[i] * (x * x + y * y);
            }
            out.turn = std::atan2(s, c);
            out.x = mn - (std::cos(out.turn) * mx - std::sin(out.turn) * my);
            out.y = me - (std::sin(out.turn) * mx + std::cos(out.turn) * my);
            good = 0;
            for (size_t i = 0; i < pairs.size(); ++i) {
                double n, e;
                out.apply(pairs[i].x, pairs[i].y, n, e);
                const double off = std::hypot(n - pairs[i].north, e - pairs[i].east) / std::hypot(pairs[i].sigma, kDrift * (way - pairs[i].way));
                robust[i] = off < kHuber ? 1 : kHuber / off;
                good += robust[i];
            }
        }
        // As many proofs as there are minutes, not as there are fixes.
        const double proofs = std::min(good, 1 + std::fabs(pairs.back().t - pairs.front().t) / kSameError);
        const double one = std::sqrt(static_cast<double>(pairs.size()) / sum);
        sigma = one / std::sqrt(proofs);
        turn_sigma = std::max(0.5 * kDegree, one / std::sqrt(proofs) / std::sqrt(std::max(1.0, spread / sum)));
        middle_x = mx; middle_y = my;
        return true;
    }

    /// Goes a part of the way from the join that is shown to another one, as seen from the place of the car.
    void approach(const Flat& to, double x, double y, double part) {
        double n0, e0, n1, e1;
        shown.apply(x, y, n0, e0);
        to.apply(x, y, n1, e1);
        const double turn = wrap(shown.turn + part * wrap(to.turn - shown.turn)), n = n0 + part * (n1 - n0), e = e0 + part * (e1 - e0);
        shown.turn = turn;
        shown.x = n - (std::cos(turn) * x - std::sin(turn) * y);
        shown.y = e - (std::sin(turn) * x + std::cos(turn) * y);
    }
};

PlaceJoin::PlaceJoin() : impl_(new Impl) {}
PlaceJoin::~PlaceJoin() = default;
void PlaceJoin::reset() { *impl_ = Impl(); }

void PlaceJoin::add(const GpsFix& fix, const SlamPose& pose) {
    Impl& m = *impl_;
    const double x = pose.place[0], y = pose.place[1];
    if (!usable(fix) || !sized(pose) || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(pose.way)) return;
    const double accuracy = accuracyOf(fix), sigma = kOneAxis * accuracy;
    if (accuracy > 100) return;
    if (!m.map.set) m.map.begin(fix.lat, fix.lon);
    if (!m.any_piece || pose.piece != m.piece || fix.t < m.t - 5) {     // what was joined before was another ground plan
        m.pairs.clear();
        m.piece = pose.piece;
        m.any_piece = true;
        m.current = false;
    }
    const double dt = std::clamp(fix.t - m.t, 0.0, 10.0);
    m.t = fix.t;
    Pair p;
    p.t = fix.t;
    p.x = x; p.y = y; p.down = pose.place[2];
    m.map.to(fix.lat, fix.lon, p.north, p.east);
    p.way = pose.way;
    p.sigma = sigma;
    p.has_up = fix.has_altitude && std::isfinite(fix.altitude);
    p.up = static_cast<double>(fix.altitude);

    bool good = true;
    if (fix.has_speed && std::isfinite(fix.speed) && std::isfinite(pose.speed_sigma)) {
        const double v = std::hypot(static_cast<double>(pose.speed[0]), static_cast<double>(pose.speed[1]), static_cast<double>(pose.speed[2]));
        const double sure = std::hypot(std::max(0.3, std::isfinite(fix.speed_accuracy) ? static_cast<double>(fix.speed_accuracy) : 0.5), static_cast<double>(pose.speed_sigma));
        good = std::fabs(v - static_cast<double>(fix.speed)) < 4 * sure + 0.05 * v;
    }
    if (m.known && m.current) {
        double n, e;
        m.shown.apply(x, y, n, e);
        good = good && std::hypot(n - p.north, e - p.east) < std::max(kGateMetres, kGate * std::hypot(m.sigma, sigma, kDriftAlone * (pose.way - m.way_good)));
    }
    if (!good) return;
    m.last_good = fix.t;
    m.way_good = pose.way;
    m.accuracy = accuracy;
    if (p.has_up) {
        const double lift = p.up + p.down;
        m.lift = m.lift_known ? m.lift + share(dt, 30) * (lift - m.lift) : lift;
        m.lift_known = true;
    }
    if (m.pairs.empty() || p.way > m.pairs.back().way + kSpacing || p.way < m.pairs.back().way) m.pairs.push_back(p);
    while (!m.pairs.empty() && p.way - m.pairs.front().way > kWindow) m.pairs.pop_front();

    Flat to;
    if (!m.solve(pose.way, to)) return;
    if (!m.known || !m.current) { m.shown = to; m.known = m.current = true; }
    else m.approach(to, x, y, share(dt, kSlow));
}

MapPlace PlaceJoin::place(const SlamPose& pose) const {
    const Impl& m = *impl_;
    MapPlace r;
    if (!m.known || !placed(pose) || !std::isfinite(pose.place[0]) || !std::isfinite(pose.place[1])) return r;
    double n, e;
    m.shown.apply(pose.place[0], pose.place[1], n, e);
    m.map.from(n, e, r.lat, r.lon);
    r.known = true;
    r.heading = static_cast<float>(wrap(m.shown.turn + static_cast<double>(levelHeading(pose))));
    r.altitude = m.lift_known ? static_cast<float>(m.lift - pose.place[2]) : 0;
    r.estimated = !(pose.t - m.last_good < kOld);
    const double way = std::max(0.0, pose.way - m.way_good), from = std::hypot(pose.place[0] - m.middle_x, pose.place[1] - m.middle_y);
    // The direction drifts for as long as GPS is gone.
    const double drift = pose.t - m.last_good > kOld ? 0.04 * kDegree * (pose.t - m.last_good) : 0;
    double one = std::hypot(m.sigma, m.turn_sigma * from, std::hypot(kDriftAlone * way, way * drift / 2));
    if (pose.piece != m.piece || !m.current) one = std::hypot(one, 10 + (std::isfinite(pose.place_sigma) ? static_cast<double>(pose.place_sigma) : 50.0));
    r.sigma = static_cast<float>(one / kOneAxis);
    r.heading_sigma = static_cast<float>(std::min(kPi, std::hypot(m.turn_sigma, drift, pose.piece != m.piece || !m.current ? 10 * kDegree : 0.0)));
    return r;
}

bool PlaceJoin::level(double lat, double lon, double& x, double& y) const {
    const Impl& m = *impl_;
    if (!m.known || !std::isfinite(lat) || !std::isfinite(lon)) return false;
    double n, e;
    m.map.to(lat, lon, n, e);
    m.shown.back().apply(n, e, x, y);
    return true;
}

} // namespace miles
