#ifndef MILES_DRIVE_MOUNT_GRAVITY_HPP
#define MILES_DRIVE_MOUNT_GRAVITY_HPP

#include "miles/motion.hpp"
#include <array>
#include <cmath>
#include <cstdint>

namespace miles {

/**
 * Asks gravity whether the phone really sits differently in its holder.
 *
 * A car that creeps over a ledge tips by 20 degrees within a second. For MotionFilter that looks like a phone that was tipped,
 * because on a road a slow car never does that. But the ground levels out again, and a phone that was tipped stays so: then
 * gravity comes from another side on average, for good. Turns to the side leave gravity where it is, so they cannot be checked.
 */
class MountGravity {
public:
    static constexpr int kGap = 2, kWindow = 15;             ///< Left out next to the turn, then averaged on both sides [s]

    /// Accelerometer, in the axes of the camera.
    void add(Time t, const Vec3& force) {
        if (!std::isfinite(force.x + force.y + force.z) || !std::isfinite(t)) return;
        const auto second = static_cast<int64_t>(std::floor(t));
        if (ring_[head_].second != second) ring_[head_ = (head_ + 1) % ring_.size()] = {second, {}, 0};
        Mean& m = ring_[head_];
        m.sum = {m.sum.x + force.x, m.sum.y + force.y, m.sum.z + force.z};
        ++m.n;
    }

    /// Large enough, and more forwards or sideways than around.
    static bool canTell(const MountTurn& m) { return tip(m) > 0.1f && tip(m) > std::fabs(m.yaw); }
    /// From then on confirms() knows what there is to know.
    static Time ready(const MountTurn& m) { return m.t + kGap + kWindow + 1; }

    /// At least half of the turn is still there. Also true when there is nothing to compare: better a zero lost than a wrong one.
    bool confirms(const MountTurn& m) const {
        Vec3 before, after;
        if (!mean(m.t - kGap - kWindow, m.t - kGap, before) || !mean(m.t + kGap, m.t + kGap + kWindow, after)) return true;
        const float pitch = std::atan2(-after.x, -after.z) - std::atan2(-before.x, -before.z);
        const float roll = std::atan2(-after.y, -after.z) - std::atan2(-before.y, -before.z);
        return pitch * m.pitch + roll * m.roll > 0.5f * tip(m) * tip(m);
    }

private:
    struct Mean { int64_t second = INT64_MIN; Vec3 sum; int n = 0; };

    static float tip(const MountTurn& m) { return std::hypot(m.pitch, m.roll); }

    bool mean(Time from, Time to, Vec3& out) const {
        Vec3 sum;
        int  n = 0;
        for (const Mean& m : ring_) {
            const auto begin = static_cast<Time>(m.second);
            if (m.n == 0 || begin < from || begin + 1 > to) continue;
            sum = {sum.x + m.sum.x, sum.y + m.sum.y, sum.z + m.sum.z};
            n += m.n;
        }
        // Lying on its side or upside down the angles mean nothing.
        if (n < 100 || -sum.z < 0.3f * static_cast<float>(n) * 9.81f) return false;
        out = sum;
        return true;
    }

    std::array<Mean, 2 * (kGap + kWindow) + 4> ring_;
    size_t head_ = 0;
};

} // namespace miles

#endif
