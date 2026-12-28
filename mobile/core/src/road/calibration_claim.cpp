#include "calibration_claim.hpp"
#include <algorithm>
#include <cmath>

namespace miles {
namespace calib {
namespace {

constexpr double kDegree = 3.14159265358979323846 / 180;

// Vanishing points, about ten per second
constexpr size_t kGlance = 5;                 // beside a road that fits
constexpr size_t kLook = 12;                  // without the road
constexpr size_t kLongLook = 40;              // without the road, for a new angle: longer than most hilltops

// With a height that is wrong by a quarter the lane has a width that hardly any lane has.
constexpr float  kNarrow = 2.7f, kWide = 4.2f; // m
constexpr float  kNarrowMotorway = 3.25f, kWideMotorway = 4.0f;
constexpr int    kLanes = 3, kOdd = 12;       // pictures

constexpr int    kTurn = 25;                  // Pictures, about ten per second

// Comparisons of the road, up to ten per second
constexpr int    kFew = 3, kEnough = 5;
constexpr double kSizeKnown = 0.09;           // One standard deviation; with more nothing is known about the height
constexpr double kSizeOff = 0.10;

struct Angles { double pitch, yaw; };         // Largest difference to the claim
constexpr Angles kSure{0.35 * kDegree, 0.6 * kDegree};      // One witness alone
constexpr Angles kLinesSure{0.4 * kDegree, 0.6 * kDegree};
constexpr Angles kBoth{0.6 * kDegree, 1.0 * kDegree};       // Lines, if the road agrees with them
constexpr Angles kRoadToo{0.8 * kDegree, 0.8 * kDegree};    // The road, if the lines agree with it
constexpr Angles kAgree{0.5 * kDegree, 0.5 * kDegree};      // Both witnesses with each other
constexpr Angles kNudge{1.6 * kDegree, 1.6 * kDegree};      // Somebody touched the phone; it is still the same holder

float median(const std::vector<float>& all, size_t latest) {
    std::vector<float> v(all.end() - static_cast<long>(std::min(latest, all.size())), all.end());
    const auto middle = v.begin() + static_cast<long>(v.size() / 2);
    std::nth_element(v.begin(), middle, v.end());
    return *middle;
}

void keep(std::vector<float>& v, double x) {
    if (v.size() >= kLongLook) v.erase(v.begin());
    v.push_back(static_cast<float>(x));
}

bool within(double pitch, double yaw, const Angles& most) { return std::fabs(pitch) < most.pitch && std::fabs(yaw) < most.yaw; }

} // namespace

Belief usual(const CameraPose& p) {
    Belief b;
    b.add(PITCH, p.pitch, 0.3 * kDegree);
    b.add(YAW, p.yaw, 0.3 * kDegree);
    b.add(ROLL, p.roll, 0.6 * kDegree);
    b.add(SIZE, std::log(p.height), 0.04);
    return b;
}

void Claim::open(const CameraPose& pose) {
    pose_ = pose;
    pose_.valid = false;
    claimed_ = pose_;
    open_ = true;
    aimed_ = false;
    restart();
}

void Claim::restart() {
    pitch_.clear();
    yaw_.clear();
    lanes_ = odd_ = 0;
    flow_.reset();
    ground_ = GroundSum();
    waited_ = compared_ = found_ = 0;
}

bool Claim::stepsBack() const { return pitch_.size() < kGlance && found_ < kFew && waited_ / kTurn % 2 == 1; }

void Claim::turn(double pitch, double yaw, double roll) {
    for (CameraPose* p : {&pose_, &claimed_}) {
        p->pitch += static_cast<float>(pitch);
        p->yaw += static_cast<float>(yaw);
        p->roll += static_cast<float>(roll);
    }
    restart();
}

void Claim::sees(double pitch, double yaw) {
    keep(pitch_, pitch);
    keep(yaw_, yaw);
}

void Claim::seesLane(float lane_width, bool motorway) {
    if (lane_width > (motorway ? kNarrowMotorway : kNarrow) && lane_width < (motorway ? kWideMotorway : kWide)) ++lanes_;
    else ++odd_;
}

void Claim::compares(const Image& image, float pitch_offset, float ahead, float turn) {
    Estimate wide;                            // The road must be free to contradict
    const double mean[UNKNOWNS] = {pose_.pitch, pose_.yaw, pose_.roll, std::log(pose_.height)};
    const double sigma[UNKNOWNS] = {1.5 * kDegree, 2 * kDegree, 1.5 * kDegree, 0.12};
    std::copy(mean, mean + UNKNOWNS, wide.mean);
    std::copy(sigma, sigma + UNKNOWNS, wide.sigma);
    if (!flow_.update(image, pose_, pitch_offset, ahead, turn, 0.3f, shifts_)) return;
    ++compared_;
    ground_.add(shifts_, pose_, wide);
    found_ = ground_.pairs();
}

Claim::Word Claim::lines(size_t latest) const {
    Word w;
    w.given = pitch_.size() >= kGlance;
    if (!w.given) return w;
    w.off[PITCH] = median(pitch_, latest) - pose_.pitch;
    w.off[YAW] = median(yaw_, latest) - pose_.yaw;
    return w;
}

Claim::Word Claim::road(Belief& all) const {
    Word w;
    double sigma = 0;
    if (found_ < kFew || !ground_.belief(all)) return w;
    if (!all.single(PITCH, w.off[PITCH], sigma) || !all.single(YAW, w.off[YAW], sigma) || !all.single(SIZE, w.off[SIZE], sigma)) return w;
    w.off[PITCH] -= pose_.pitch;
    w.off[YAW] -= pose_.yaw;
    w.off[SIZE] -= std::log(pose_.height);
    w.given = sigma < kSizeKnown;
    return w;
}

/// True if the claim now looks elsewhere. The lines may also have been those of a hilltop or of a change of lane: then it looks back.
bool Claim::aim(const Word& lines, const Word& road) {
    if (pitch_.size() < kLook) {
        // Without lines the road alone may tell the new angle, if it is still found there.
        if (lines.given || !road.given || found_ < 2 * kEnough || within(road.off[PITCH], road.off[YAW], kBoth)) return false;
        pose_.pitch += static_cast<float>(road.off[PITCH]);
        pose_.yaw += static_cast<float>(road.off[YAW]);
        aimed_ = true;
    } else {
        const float p = median(pitch_, 2 * kLook), y = median(yaw_, 2 * kLook);
        const bool same = road.given && within(road.off[PITCH] - lines.off[PITCH], road.off[YAW] - lines.off[YAW], kAgree);
        const bool back = aimed_ && within(p - claimed_.pitch, y - claimed_.yaw, kLinesSure);
        if (!back && within(p - pose_.pitch, y - pose_.yaw, same ? kLinesSure : kBoth)) return false;
        aimed_ = !back;
        pose_.pitch = back ? claimed_.pitch : p;
        pose_.yaw = back ? claimed_.yaw : y;
    }
    flow_.reset();
    ground_ = GroundSum();
    compared_ = found_ = lanes_ = odd_ = 0;
    return true;
}

bool Claim::confirmed(Belief& known, Belief& seen) {
    ++waited_;
    Belief all;
    const Word l = lines(kLongLook), r = road(all);
    bool size = std::fabs(r.off[SIZE]) < kSizeOff;
    // Another height needs more than a glance at the road.
    const bool enough = found_ >= (size ? kEnough : 2 * kEnough) && 2 * found_ >= compared_;
    bool sure = r.given && enough && within(r.off[PITCH], r.off[YAW], kSure);
    if (!sure && aim(l, r)) return false;
    if (l.given && r.given) {
        sure |= (size || enough) && within(l.off[PITCH], l.off[YAW], kBoth) && within(r.off[PITCH], r.off[YAW], kRoadToo);
    } else if (l.given && within(pose_.pitch - claimed_.pitch, pose_.yaw - claimed_.yaw, kNudge)) {
        // The road says nothing. Both angles about right by chance: that hardly ever happens.
        size = lanes_ >= kLanes && lanes_ >= odd_;
        sure = pitch_.size() >= (aimed_ ? kLongLook : kLook) && within(l.off[PITCH], l.off[YAW], kLinesSure) && (size || odd_ >= kOdd);
    }
    if (!sure) return false;

    seen = Belief();
    if (l.given && within(l.off[PITCH], l.off[YAW], kBoth)) {
        seen.add(PITCH, pose_.pitch + l.off[PITCH], 0.4 * kDegree);
        seen.add(YAW, pose_.yaw + l.off[YAW], 0.5 * kDegree);
    }
    if (r.given) seen.add(all);
    known = usual(pose_);
    if (aimed_) {
        // The angles come from the witnesses alone. The holder is still the same, so its height counts, but less.
        known = Belief();
        known.add(PITCH, pose_.pitch, 1.5 * kDegree);
        known.add(YAW, pose_.yaw, 2.0 * kDegree);
        known.add(ROLL, pose_.roll, 1.0 * kDegree);
        known.add(SIZE, std::log(pose_.height), 0.06);
    }
    if (!size) known.info[SIZE][SIZE] = known.value[SIZE] = 0;
    return true;
}

} // namespace calib
} // namespace miles
