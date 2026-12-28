#include "miles/signs.hpp"
#include "limit_keeper.hpp"
#include "miles/road.hpp"
#include "sign_net.hpp"
#include "sign_track.hpp"
#include <algorithm>
#include <cmath>

namespace miles {
namespace {

constexpr float kAbove = 0.345f, kSearched = 0.413f;       // of the focal length: searched rows, up to a gantry 20 m ahead
constexpr float kSlowest = 0.3f;                           // [m/s] below, the car stands
constexpr float kSpeedKnown = 3.0f;                        // [m/s] accepted uncertainty
constexpr double kLongestGap = 3.0;                        // [s] between pictures
constexpr double kMissedSign = 5.0;                        // [s] without pictures: the limit may have changed

/// Usable as one frame of a drive? Pictures come from outside and may be anything.
bool sound(const Image& i) {
    const auto pixels = static_cast<size_t>(std::max(0, i.width())) * static_cast<size_t>(std::max(0, i.height()));
    return i.width() >= 64 && i.height() >= 64 && i.width() <= 8192 && i.height() <= 8192 && i.rgb.size() == pixels * 3 &&
           i.cam.fx > 1 && i.cam.fy > 1 && std::isfinite(i.cam.fx + i.cam.fy + i.cam.cx + i.cam.cy);
}

bool sound(const CameraPose& p) {
    const auto small = [](float angle) { return std::fabs(angle) < 0.7f; };          // false for NaN
    return small(p.pitch) && small(p.yaw) && small(p.roll) && p.height > 0.5f && p.height < 5.0f;
}

} // namespace

struct SignReader::Impl {
    SignNet     net;
    SignTracker tracker;
    LimitKeeper keeper;
    Spot        car;
    Time        last = -1;
    SpeedLimit  limit;
    std::vector<Disc>         discs;
    std::vector<Reading>      readings;
    std::vector<SignSighting> seen;

    void clear() {
        tracker.reset();
        keeper.reset();
        car = {};
        last = -1;
        limit = {};
        seen.clear();
    }

    void look(const Image& image, const CameraPose& pose, float pitch_offset) {
        int first = 0, rows = image.height() * 3 / 4;      // until the mount is known the signs may be anywhere
        if (pose.valid) {
            const float horizon = RoadView{image.cam, pose, pitch_offset}.horizon(image.cam.cx);
            rows = static_cast<int>(kSearched * image.cam.fy);
            first = std::clamp(static_cast<int>(horizon - kAbove * image.cam.fy), 0, std::max(0, image.height() - rows));
        }
        net.find(image, first, rows, discs);
        net.read(image, discs, readings);
        for (size_t i = 0; i < readings.size(); ++i) {
            const auto&  p = readings[i].sign;
            const size_t c = static_cast<size_t>(std::max_element(p.begin(), p.end()) - p.begin());
            if (c == kOtherClass || p[c] < 0.5f) continue;
            const Disc&  d = discs[i];
            SignSighting s;
            const float  half = (d.board() ? d.w : d.d) / 2;
            s.kmh = limitOf(c);
            s.town = d.board();
            s.score = p[c];
            s.box = {d.x - half, d.y - d.d / 2, d.x + half, d.y + d.d / 2};
            s.wet_plate = readings[i].plate[PLATE_WET] > 0.5f;
            seen.push_back(s);
        }
    }
};

SignReader::SignReader() : impl_(std::make_unique<Impl>()) {}
SignReader::~SignReader() = default;

bool SignReader::load(const std::string& path, int threads) {
    impl_->clear();
    return impl_->net.load(path, threads);
}

void SignReader::reset() { impl_->clear(); }

const std::vector<SignSighting>& SignReader::sightings() const { return impl_->seen; }

SpeedLimit SignReader::update(const Image& image, const EgoMotion& ego, const CameraPose& pose) {
    Impl& m = *impl_;
    m.seen.clear();
    if (!m.net.loaded() || !sound(image) || !std::isfinite(image.t)) return m.limit;
    const double dt = m.last < 0 ? 0 : image.t - m.last;
    if (dt < 0) return m.limit;                            // older than what we already know
    m.last = image.t;

    // Without a trustworthy speed nobody can tell a sign from a sticker on the car ahead.
    const bool moving_known = ego.speed_sigma < kSpeedKnown && std::isfinite(ego.speed) && std::isfinite(ego.yaw_rate);
    // A sign was ahead when the pictures stopped: it may be behind us now, and nobody has read it.
    if (dt > kMissedSign || (dt > kLongestGap && m.tracker.following())) m.keeper.reset();
    if (!moving_known || dt > kLongestGap) m.tracker.reset();
    if (moving_known) m.car.speed = ego.speed;
    if (moving_known && ego.speed > kSlowest) {
        const double way = static_cast<double>(ego.speed) * dt;
        const float  turn = ego.yaw_rate * static_cast<float>(dt), middle = m.car.heading + turn / 2;
        m.car.driven += way;
        m.car.x += way * std::cos(middle);
        m.car.y += way * std::sin(middle);
        m.car.heading += turn;
    }

    const CameraPose mount = sound(pose) ? pose : CameraPose{};
    const float      pitch_offset = std::fabs(ego.pitch_offset) < 0.2f ? ego.pitch_offset : 0.0f;
    m.look(image, mount, pitch_offset);
    std::vector<PassedSign> passed;
    if (moving_known) passed = m.tracker.update(image.cam, mount, pitch_offset, m.car, m.discs, m.readings);
    m.limit = m.keeper.update(m.car, passed);
    return m.limit;
}

} // namespace miles
