#include "lanes_model.hpp"
#include "lanes_votes.hpp"
#include "miles/road.hpp"
#include <algorithm>
#include <cmath>

namespace miles {
namespace {

constexpr float kMinWidth = 2.5f, kMaxWidth = 4.3f;   // m, own lane
constexpr float kNextLane = 5.2f;                     // m, lines farther away belong to the next lane
constexpr float kSharpest = 0.025f;                   // 1/m, tighter turns are junctions

float ramp(float v, float from, float to) { return std::clamp((v - from) / (to - from), 0.0f, 1.0f); }

/// How believable a lane of this width is.
float widthScore(float w) {
    return ramp(w, kMinWidth, 2.8f) * ramp(w, kMaxWidth, 3.9f);
}

/// In a steady bend the stripes point to different places. This takes the bend out again.
void straighten(std::vector<lanes::Segment>& stripes, const lanes::CameraAxes& axes, float height, float curvature) {
    for (lanes::Segment& s : stripes) {
        const auto aside = [&](float p, float q) {
            const Vec3 ray = axes.toRoad(p, q);
            return 0.5f * curvature * height / std::max(ray.z / ray.x, height / 60);
        };
        const float near = aside(s.p_near, s.q_near), far = aside(s.p_near + s.slope * (s.q_far - s.q_near), s.q_far);
        s.slope -= (far - near) / (s.q_far - s.q_near);
        s.p_near -= near;
    }
}

} // namespace

struct LaneFinder::Impl {
    lanes::MarkScanner    scan;
    lanes::VanishingVotes votes;
    std::vector<lanes::Segment> stripes;
    lanes::LaneModel      model, rival;
    float                 since_check = 0;   ///< Time since the lines were compared with a fresh search [s]
    int                   lost = 0;          ///< Comparisons in a row won by the fresh search

    Time       last = 0;
    bool       started = false;
    lanes::Course course;               ///< Of the own path, smoothed
    CameraPose used;                    ///< Pose the lines refer to
    float      offset = 0;              ///< Pitch offset in use
    float      conflict = 0;            ///< Time the votes disagree with the given pose [s]
    bool       sure = false;            ///< The pose in use is confirmed
    CameraPose told;                    ///< The pose that was given last time
    bool       known = false;           ///< It was valid
    float      width = 0;               ///< Of the own lane, smoothed [m]
    float      width_proof = 0;         ///< Driven while the lane had this width [m]
    float      since_width = 0;         ///< Driven since the width was seen [m]
    int        left = -1, right = -1;   ///< Lines of the model
    Intrinsics cam;
    bool       point = false;
    float      point_u = 0, point_v = 0, point_confidence = 0;

    float confidence(const lanes::Line& l) const;
    void  choose();
    void  learnWidth(float seen, float ahead);
    void  learnFromNeighbour(float ahead);
    bool  contradicted() const;
    void  findPoint(bool straight);
    LaneState result(float ahead, bool turning);
};

float LaneFinder::Impl::confidence(const lanes::Line& l) const {
    if (!l.used) return 0;
    const float clear = ramp(l.cover - 1.2f * l.chance, 0.03f, 0.15f);
    // Edges of vehicles ahead look like far pieces of a line that never comes near.
    const float near = ramp(l.cover_near, 0.04f, 0.12f);
    // A solid line that is suddenly missing has ended. Between dashes this is normal.
    const float there = l.cover_near > 0.5f ? ramp(l.cover_now / l.cover_near, 0.1f, 0.4f) : 1.0f;
    return clear * near * there * l.proof * ramp(l.sigma, 0.3f, 0.1f) * ramp(l.sigma_far, 1.0f, 0.4f);
}

/// Picks the two lines that make the most believable own lane.
void LaneFinder::Impl::choose() {
    const int n = lanes::LaneModel::kLines;
    float best = 0.15f;
    int bl = -1, br = -1;
    for (int i = 0; i < n; ++i) for (int j = 0; j < n; ++j) {
        const lanes::Line &l = model.line(i), &r = model.line(j);
        if (!l.used || !r.used || l.c0 > 0.3f || r.c0 < -0.3f || r.c0 - l.c0 < kMinWidth) continue;
        float s = std::sqrt(confidence(l) * confidence(r)) * widthScore(r.c0 - l.c0);
        if (i == left) s *= 1.15f;
        if (j == right) s *= 1.15f;
        if (l.c0 > 0 || r.c0 < 0) s *= 0.8f;
        if (s > best) { best = s; bl = i; br = j; }
    }
    if (bl < 0) {
        // One side only: the best line at a possible distance.
        for (int i = 0; i < n; ++i) {
            const lanes::Line& l = model.line(i);
            const float c = confidence(l) * ramp(std::fabs(l.c0), 3.6f, 2.6f) * ramp(std::fabs(l.c0), 0.2f, 0.8f);
            if (c <= best) continue;
            best = c;
            bl = l.c0 < 0 ? i : -1;
            br = l.c0 < 0 ? -1 : i;
        }
    }
    left = bl;
    right = br;
}

void LaneFinder::Impl::learnWidth(float seen, float ahead) {
    if (since_width > 150 || std::fabs(seen - width) > 0.35f) { width = seen; width_proof = 0; }
    width += 0.1f * (seen - width);
    width_proof += ahead;
    since_width = 0;
}

/// Lanes beside each other are about equally wide: if only one border of the own lane is
/// marked, the lane behind that border gives the width.
void LaneFinder::Impl::learnFromNeighbour(float ahead) {
    const lanes::Line& seen = model.line(left >= 0 ? left : right);
    for (int i = 0; i < lanes::LaneModel::kLines; ++i) {
        const lanes::Line& l = model.line(i);
        const float w = left >= 0 ? seen.c0 - l.c0 : l.c0 - seen.c0;
        if (confidence(l) > 0.6f && widthScore(w) == 1) { learnWidth(w, ahead); return; }
    }
}

/// True if there are signs of the missing border at another place than the width says.
bool LaneFinder::Impl::contradicted() const {
    const float side = left >= 0 ? 1.0f : -1.0f, seen = model.line(left >= 0 ? left : right).c0;
    const auto elsewhere = [&](float c0) {
        const float w = side * (c0 - seen);
        return w > kMinWidth && w < kNextLane && std::fabs(w - width) > 0.3f;
    };
    for (int i = 0; i < lanes::LaneModel::kLines; ++i) {
        const lanes::Line& l = model.line(i);
        if (l.used && l.hits > 5 && elsewhere(l.c0)) return true;
    }
    // Where a lane begins or ends its border is not parallel to the others, so the model misses it.
    const lanes::CameraAxes axes(used, offset);
    const lanes::Shape&     s = model.shape();
    const auto locate = [&](float p, float q, float& c0) {
        const Vec3  ray = axes.toRoad(p, q);
        const float d = used.height / std::max(ray.z / ray.x + s.tilt, 0.02f);
        c0 = d * (ray.y / ray.x - s.heading - d * (s.bend + d * s.twist));
        return d;
    };
    for (const lanes::Segment& g : scan.segments()) {
        float near, far;
        const float d = locate(g.p_near, g.q_near, near);
        const float length = locate(g.p_near + g.slope * (g.q_far - g.q_near), g.q_far, far) - d;
        if (d < 25 && length > 2 && std::fabs(far - near) < 0.12f * length && elsewhere(near)) return true;
    }
    return false;
}

void LaneFinder::Impl::findPoint(bool straight) {
    point = false;
    if (!straight) return;
    const auto set = [this](float p, float q, float c) {
        point = true;
        point_u = cam.cx + cam.fx * p;
        point_v = cam.cy + cam.fy * q;
        point_confidence = c;
    };
    float vp = 0, vq = 0, vc = 0;
    const bool voted = votes.find(vp, vq, vc);
    float heading, tilt, sh, st, p, q;
    if (model.active() && model.meet(heading, tilt, sh, st)) {
        const float quality = 1 / (1 + (sh * sh + st * st) / (0.005f * 0.005f));
        const lanes::CameraAxes axes(used, offset);
        if (quality > 0.2f && axes.toCamera({1, heading, -tilt}, p, q)) {
            // With a wrong pose lines may be fitted to a wrong point: ask the votes.
            const bool agreed = std::fabs(p - vp) < 0.02f && std::fabs(q - vq) < 0.015f;
            if (voted && vc > 0.3f ? agreed : sure) { set(p, q, quality); return; }
        }
    }
    if (voted) set(vp, vq, 0.4f * vc);
}

LaneState LaneFinder::Impl::result(float ahead, bool turning) {
    LaneState out;
    out.curvature = course.curvature;
    if (!model.active() || turning) { left = right = -1; return out; }
    choose();
    const lanes::Shape& s = model.shape();
    const auto fill = [&](const lanes::Line& l) {
        LaneLine o;
        o.c0 = l.c0; o.c1 = s.heading; o.c2 = s.bend; o.c3 = s.twist;
        o.x_begin = l.x_begin; o.x_end = l.x_end;
        o.confidence = confidence(l);
        o.dashed = l.cover_near < 0.6f;
        return o;
    };
    if (left >= 0) out.left = fill(model.line(left));
    if (right >= 0) out.right = fill(model.line(right));
    if (left >= 0 && right >= 0) {
        const float w = out.right.c0 - out.left.c0;
        out.width = w;
        // No lane changes its width at once. Other borders in a jam are edges of vehicles.
        const bool strange = width_proof > 15 && since_width < 8 && std::fabs(w - width) > 0.35f;
        const float sure_of_both = std::min(out.left.confidence, out.right.confidence);
        out.valid = !strange && sure_of_both > 0.35f;
        if (!strange && sure_of_both > 0.6f) learnWidth(w, ahead);
    } else if (left >= 0 || right >= 0) {
        learnFromNeighbour(ahead);
        if (width_proof > 15 && since_width < 150 && !contradicted()) {
            const LaneLine& seen = left >= 0 ? out.left : out.right;
            LaneLine&       other = left >= 0 ? out.right : out.left;
            other = seen;
            other.c0 += left >= 0 ? width : -width;
            other.x_begin = other.x_end = other.confidence = 0;      // calculated, not seen
            other.dashed = false;
            out.width = width;
            out.valid = seen.confidence > 0.6f && out.left.c0 < 0.2f && out.right.c0 > -0.2f;
        }
    }
    if (!out.valid) { out.left = out.right = LaneLine(); out.width = 0; return out; }
    out.curvature = 2 * (s.bend + 30 * s.twist);
    for (int i = 0; i < lanes::LaneModel::kLines; ++i) {
        const lanes::Line& l = model.line(i);
        const float c = confidence(l);
        if (c < 0.4f) continue;
        const float gl = out.left.c0 - l.c0, gr = l.c0 - out.right.c0;
        if (gl > 2.2f && gl < 4.6f && c > out.left2.confidence) out.left2 = fill(l);
        if (gr > 2.2f && gr < 4.6f && c > out.right2.confidence) out.right2 = fill(l);
    }
    return out;
}

LaneFinder::LaneFinder() : impl_(new Impl) {}
LaneFinder::~LaneFinder() = default;
void LaneFinder::reset() { impl_.reset(new Impl); }

LaneState LaneFinder::update(const Image& image, const CameraPose& given, const EgoMotion& ego) {
    Impl& m = *impl_;
    float dt = m.started ? static_cast<float>(image.t - m.last) : 0.0f;
    if (dt < 0 || dt > 1.0f) {              // gap or jump in time: nothing of the old lines is valid
        m.model.reset();
        m.votes.reset();
        dt = 0;
    }
    m.last = image.t;
    m.cam = image.cam;

    const bool usable = std::isfinite(given.pitch) && std::isfinite(given.yaw) && std::isfinite(given.roll) &&
                        given.height > 0.3f && given.height < 5;
    const CameraPose pose = usable ? given : CameraPose();

    const bool  known = std::isfinite(ego.speed) && ego.speed_sigma < 5;
    const float speed = known ? std::max(0.0f, ego.speed) : 0.0f;
    const float yaw_rate = std::isfinite(ego.yaw_rate) ? ego.yaw_rate : 0.0f;
    const float ahead = speed * dt, turn = yaw_rate * dt;
    const float curvature = speed > 3 ? std::clamp(yaw_rate / speed, -0.05f, 0.05f) : 0.0f;    // of the own path [1/m]
    // Drivers correct their course in jerks, roads bend slowly.
    m.course.curvature += (curvature - m.course.curvature) * std::min(1.0f, dt / 0.7f);
    // Nobody crosses the lines much faster than 0.6 m/s.
    m.course.heading_sigma = pose.valid ? std::clamp(0.6f / std::max(speed, 1.0f), 0.02f, 0.05f) : 0.08f;
    const bool  turning = std::fabs(yaw_rate) > 0.08f && std::fabs(yaw_rate) > kSharpest * speed;
    const bool  straight = std::fabs(yaw_rate) < 0.08f && std::fabs(m.course.curvature) < 2e-3f;

    // The phone was turned: what was seen before would argue for the old position.
    constexpr float kTurned = 0.007f;
    if (m.known && (std::fabs(pose.pitch - m.told.pitch) > kTurned || std::fabs(pose.yaw - m.told.yaw) > kTurned)) {
        m.votes.reset();
        m.conflict = 0;
    }
    m.known = pose.valid;
    m.told = pose;

    // Where the lines meet tells the mounting angles before the calibration is ready.
    CameraPose use = pose;
    float p, q, c;
    bool own = false;
    if (m.votes.find(p, q, c) && c > 0.4f) {
        CameraPose seen = pose;
        lanes::aimAt(p, q, pose.roll, seen.pitch, seen.yaw);
        const float off = std::max(std::fabs(seen.pitch - pose.pitch), std::fabs(seen.yaw - pose.yaw));
        // A finished calibration is only doubted if the difference is large and lasts.
        m.conflict = off > 0.026f ? m.conflict + dt : 0.0f;
        own = pose.valid ? m.conflict > 2.0f : off > 0.014f;
        if (own) { use.pitch = seen.pitch; use.yaw = seen.yaw; }
    } else {
        m.conflict = std::max(0.0f, m.conflict - dt);
    }
    const float offset = own || !std::isfinite(ego.pitch_offset) ? 0.0f : ego.pitch_offset;
    if (m.started) {
        const float dp = use.pitch - m.used.pitch, dy = use.yaw - m.used.yaw;
        if (std::fabs(dp) > 0.03f || std::fabs(dy) > 0.03f) m.model.reset();
        else m.model.rebase(use.height / m.used.height, dp, dy);
    }
    m.used = use;
    m.sure = pose.valid && !own;
    m.offset = offset;
    m.started = true;

    const lanes::CameraAxes axes(use, offset);
    m.scan.scan(image, axes, use.height, pose.valid || own ? 0.0f : 0.05f);
    if (straight && (speed > 3 || !known)) {
        m.stripes = m.scan.segments();
        straighten(m.stripes, axes, use.height, m.course.curvature);
        // Once the pose is known the votes only watch for a moved phone: forget faster.
        m.votes.add(m.stripes, m.sure ? 2 * dt : dt);
    }

    // At walking speed one picture shows nearly the same road as the next.
    const float news = known ? std::min(1.0f, speed / 8) : 1.0f;
    m.since_width += known ? ahead : 10 * dt;
    if (turning) {
        m.model.reset();
    } else if (m.model.active()) {
        m.model.predict(ahead, turn, dt, m.course);
        m.model.update(m.scan, use.height, news);
    }
    if (!turning) {
        // Lines can lock on something parallel to nothing. A search without memory finds out.
        m.since_check += m.model.active() ? news * dt : dt;
        if (!m.model.active()) {
            if (m.since_check > 0.15f) {
                m.since_check = 0;
                m.model.search(m.scan, use.height, m.course);
            }
        } else if (m.since_check > (m.lost > 0 || m.left < 0 || m.right < 0 ? 0.25f : 1.0f)) {
            m.since_check = 0;
            m.rival.search(m.scan, use.height, m.course);
            const float a = m.model.score(m.scan, use.height, m.course), b = m.rival.score(m.scan, use.height, m.course);
            // The better the present lines, the more is needed to give them up.
            const float good = m.left < 0 || m.right < 0 ? 0.0f : std::min(m.confidence(m.model.line(m.left)), m.confidence(m.model.line(m.right)));
            m.lost = b > (1.25f + 0.35f * good) * a ? m.lost + 1 : 0;
            if (m.lost >= 2) { m.model = m.rival; m.lost = 0; m.left = m.right = -1; }
        }
    }
    m.findPoint(straight);
    return m.result(ahead, turning);
}

bool LaneFinder::vanishingPoint(float& u, float& v, float& confidence) const {
    if (!impl_->point) return false;
    u = impl_->point_u;
    v = impl_->point_v;
    confidence = impl_->point_confidence;
    return true;
}

} // namespace miles
