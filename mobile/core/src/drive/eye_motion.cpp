#include "eye_motion.hpp"
#include <algorithm>
#include <cmath>

namespace miles {
namespace {

constexpr double kMiddle    = 0.1;        ///< A look tells the speed this long before its picture [s]
constexpr double kPause     = 0.19;       ///< Least time between two looks [s]
constexpr double kJerk      = 3.0;        ///< How fast drivers change their acceleration [m/s² per root of a second]
constexpr double kLeastSigma = 0.35;      ///< Of one look [m/s]
constexpr double kScale     = 0.04;       ///< Of the speed: the camera cannot measure the size of the world exactly
constexpr double kOdd       = 4;          ///< Standard deviations from which a look does not fit
constexpr int    kMostOdd   = 3;          ///< Then the looks are right and we are wrong
constexpr double kLost      = 1.0;        ///< Without a look for this long nothing is known [s]
constexpr double kStands    = 0.5;        ///< A standing car is seen moving at up to this speed [m/s]
constexpr float  kFastEnough = 6;         ///< For the direction [m/s]
constexpr float  kStraight  = 0.02f;      ///< [rad/s]
constexpr size_t kFewest = 10, kHeadings = 50;
constexpr float  kOtherView = 0.009f;     ///< Half a degree: below that the network goes on with the old view

double sq(double v) { return v * v; }

float middle(std::vector<float> v) {
    const auto m = v.begin() + static_cast<std::ptrdiff_t>(v.size() / 2);
    std::nth_element(v.begin(), m, v.end());
    return *m;
}

} // namespace

// ---- smoothing

void SeenMotion::add(Time t, const RoadMotion& look, const CameraPose& pose) {
    if (!std::isfinite(t) || !std::isfinite(look.speed) || !std::isfinite(look.yaw_rate)) return;
    const Time   when = t - kMiddle;
    const double speed = std::max(0.0f, look.speed);
    const double seen = std::max(kLeastSigma, std::isfinite(look.speed_sigma) ? static_cast<double>(look.speed_sigma) : 5.0);
    const double dt = when - t_;
    if (known_ && dt <= 0) { if (dt > -5) return; known_ = false; }
    if (known_ && dt > kLost) known_ = false;
    if (known_) {
        speed_ += accel_ * dt;
        ss_ += 2 * dt * sa_ + dt * dt * aa_ + sq(kJerk) * dt * dt * dt / 3;
        sa_ += dt * aa_ + sq(kJerk) * dt * dt / 2;
        aa_ += sq(kJerk) * dt;
        const double off = speed - speed_, var = ss_ + sq(seen);
        t_ = when;
        if (off * off > sq(kOdd) * var && ++odd_ < kMostOdd) return;
        if (odd_ >= kMostOdd) known_ = false;
        else {
            odd_ = 0;
            const double gs = ss_ / var, ga = sa_ / var;
            speed_ += gs * off;
            accel_ = std::clamp(accel_ + ga * off, -11.0, 6.0);
            aa_ -= ga * sa_;
            sa_ -= gs * sa_;
            ss_ -= gs * ss_;
            yaw_rate_ += 0.6 * (static_cast<double>(look.yaw_rate) - yaw_rate_);
        }
    }
    if (!known_) {
        speed_ = speed; accel_ = 0; yaw_rate_ = look.yaw_rate;
        ss_ = sq(seen); sa_ = 0; aa_ = 4;
        t_ = when;
        odd_ = 0;
        known_ = true;
    }
    if (look.speed > kFastEnough && std::fabs(look.yaw_rate) < kStraight) {
        headings_.push_back({pose.pitch + look.pitch, pose.yaw + look.yaw});
        if (headings_.size() > kHeadings) headings_.pop_front();
    }
}

EgoMotion SeenMotion::at(Time t) const {
    EgoMotion e;
    e.t = t;
    if (!known_ || !std::isfinite(t) || t - t_ > kLost + kMiddle || t < t_ - 1) return e;
    const double dt = std::max(0.0, t - t_), speed = speed_ + accel_ * dt;
    const bool   stands = speed < kStands;
    e.speed       = static_cast<float>(stands ? 0 : speed);
    e.speed_sigma = static_cast<float>(std::sqrt(std::max(0.0, ss_ + 2 * dt * sa_ + dt * dt * aa_) + sq(kScale * speed) + sq(0.12)));
    e.accel       = static_cast<float>(stands ? 0 : accel_);
    e.yaw_rate    = static_cast<float>(stands ? 0 : yaw_rate_);
    e.lateral     = e.speed * e.yaw_rate;
    return e;
}

bool SeenMotion::heading(Heading& out) const {
    if (headings_.size() < kFewest) return false;
    std::vector<float> pitch, yaw;
    for (const Heading& h : headings_) { pitch.push_back(h.pitch); yaw.push_back(h.yaw); }
    out = {middle(std::move(pitch)), middle(std::move(yaw))};
    return true;
}

// ---- thread

EyeMotion::~EyeMotion() {
    { const std::lock_guard<std::mutex> lock(mutex_); stop_ = true; }
    wake_.notify_all();
    if (thread_.joinable()) thread_.join();
}

bool EyeMotion::open(const std::string& path, int threads) {
    if (thread_.joinable() || path.empty() || !net_.load(path, threads)) return false;
    thread_ = std::thread([this] { work(); });
    return true;
}

void EyeMotion::offer(const Picture& p, const CameraPose& pose, float height, bool wait) {
    std::unique_lock<std::mutex> lock(mutex_);
    if (wait) wake_.wait(lock, [this] { return !busy_; });
    if (busy_ || !thread_.joinable() || (p.t < last_ + kPause && p.t > last_ - 5)) return;
    const int w = p.width, h = p.height, cw = w / 2, ch = h / 2;
    // Anything else makes no sense, and the analysis has already said so.
    if (!p.y || !p.u || !p.v || w < 16 || h < 16 || w > 8192 || h > 8192 || p.y_stride < w || p.uv_step < 1 || p.uv_stride < (cw - 1) * p.uv_step + 1) return;
    bytes_.resize(static_cast<size_t>(w) * static_cast<size_t>(h) + 2 * static_cast<size_t>(cw) * static_cast<size_t>(ch));
    uint8_t* to = bytes_.data();
    for (int r = 0; r < h; ++r, to += w) std::copy_n(p.y + static_cast<ptrdiff_t>(r) * p.y_stride, w, to);
    for (const uint8_t* plane : {p.u, p.v})
        for (int r = 0; r < ch; ++r) {
            const uint8_t* from = plane + static_cast<ptrdiff_t>(r) * p.uv_stride;
            for (int c = 0; c < cw; ++c, from += p.uv_step) *to++ = *from;
        }
    picture_ = p;
    picture_.y = bytes_.data();
    picture_.u = picture_.y + static_cast<ptrdiff_t>(w) * h;
    picture_.v = picture_.u + static_cast<ptrdiff_t>(cw) * ch;
    picture_.y_stride = w;
    picture_.uv_stride = cw;
    picture_.uv_step = 1;
    // Two pictures can only be compared in the same view, so it follows the calibration in steps.
    if (std::fabs(pose.pitch - pose_.pitch) > kOtherView || std::fabs(pose.yaw - pose_.yaw) > kOtherView || std::fabs(pose.roll - pose_.roll) > 2 * kOtherView) {
        pose_ = pose;
        again_ = true;
    }
    pose_.valid = height > 0;                              // only that of the height counts for the network
    pose_.height = height > 0 ? height : CameraPose().height;
    last_ = p.t;
    busy_ = true;
    lock.unlock();
    wake_.notify_all();
}

void EyeMotion::work() {
    std::unique_lock<std::mutex> lock(mutex_);
    while (true) {
        wake_.wait(lock, [this] { return stop_ || busy_; });
        if (stop_) return;
        const bool again = again_;
        again_ = false;
        const CameraPose pose = pose_;
        lock.unlock();
        if (again) net_.reset();
        RoadLook look;
        const bool seen = net_.run(picture_, pose, look);
        lock.lock();
        // After a reset the answer belongs to what was before.
        if (seen && !again_) motion_.add(look.t, look.motion, pose);
        busy_ = false;
        wake_.notify_all();
    }
}

void EyeMotion::reset() {
    const std::lock_guard<std::mutex> lock(mutex_);
    motion_.reset();
    again_ = true;
    last_ = -1e18;
}

EgoMotion EyeMotion::at(Time t) const {
    const std::lock_guard<std::mutex> lock(mutex_);
    return motion_.at(t);
}

bool EyeMotion::heading(Heading& out) const {
    const std::lock_guard<std::mutex> lock(mutex_);
    return motion_.heading(out);
}

} // namespace miles
