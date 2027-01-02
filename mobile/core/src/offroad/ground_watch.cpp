#include "offroad/ground_watch.hpp"
#include <chrono>

namespace miles::offroad {
namespace {

constexpr double kPause = 1.0 / 3, kRare = 2;       ///< Between two looks; when the phone is hot or the network slow [s]
constexpr float  kSlowNetwork = 250;                ///< [ms]
constexpr double kRecent = 1;                       ///< SLAM has to know the place within this time [s]
constexpr double kCount = 5;                        ///< [s]

} // namespace

void GroundWatch::start(const std::string& model, int threads, bool by_caller) {
    stop();
    by_caller_ = by_caller;
    ending_ = full_ = busy_ = false;
    asked_ = points_at_ = -1e18;
    looks_.clear();
    waiting_.clear();
    ms_ = 0;
    if (model.empty()) return;
    if (by_caller) ready_ = reader_.load(model, threads);
    else thread_ = std::thread([this, model, threads] { work(model, threads); });
}

void GroundWatch::stop() {
    { const std::lock_guard<std::mutex> lock(mutex_); ending_ = true; }
    wake_.notify_all();
    if (thread_.joinable()) thread_.join();
    ready_ = false;
}

void GroundWatch::clear() {
    const std::lock_guard<std::mutex> lock(map_mutex_);
    map_.clear();
}

double GroundWatch::pause() const { return tier_ <= 0 || ms_ > kSlowNetwork ? kRare : kPause; }

bool GroundWatch::wants(Time t) const {
    if (!ready_ || !std::isfinite(t)) return false;
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        if (full_ || busy_ || ending_ || (t < asked_ + pause() && t > asked_ - 5)) return false;
    }
    const auto v = slam_.view();                    // without it nobody could say where the picture belongs
    return v && v->pose.state == SlamState::TRACKING && std::fabs(t - v->pose.t) < kRecent;
}

void GroundWatch::look(const Image& image, float horizon) {
    if (!ready_ || !std::isfinite(image.t) || image.rgb.empty() || !std::isfinite(horizon)) return;
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        if (full_ || busy_ || ending_) return;
        asked_ = image.t;
        looks_.push_back(image.t);
        while (looks_.size() > 1 && (image.t - looks_.front() > kCount || looks_.front() > image.t)) looks_.pop_front();
        if (!by_caller_) {
            image_ = image;
            horizon_ = horizon;
            full_ = true;
        }
    }
    if (!by_caller_) { wake_.notify_all(); return; }
    GroundLook seen;
    read(image, horizon, seen);
    if (!seen.kind.empty() || !seen.depth.empty()) waiting_.push_back(std::move(seen));
    settle();
}

void GroundWatch::settle() {
    while (!waiting_.empty() && (enter(waiting_.front()) || waiting_.size() > 3)) waiting_.pop_front();
}

void GroundWatch::read(const Image& image, float horizon, GroundLook& out) {
    if (!reader_.run(image, reader_.area(image.cam, horizon), out)) out = GroundLook();
    out.t = image.t;
    ms_ = reader_.milliseconds();
}

bool GroundWatch::enter(const GroundLook& look) {
    const auto v = slam_.view(look.t);
    if (!v) return false;
    const std::lock_guard<std::mutex> lock(map_mutex_);
    if (v->pose.state == SlamState::TRACKING) map_.add(look, *v);
    return true;
}

void GroundWatch::drove(const SlamPose& pose, float shaking) {
    const auto v = slam_.view();
    if (!v) return;
    bool points = false;
    if (!ready_) {                                  // no network: what SLAM sees near the car is better than nothing
        const std::lock_guard<std::mutex> lock(mutex_);
        points = v->pose.state == SlamState::TRACKING && (v->pose.t > points_at_ + kPause || v->pose.t < points_at_ - 5);
        if (points) points_at_ = v->pose.t;
    }
    const std::lock_guard<std::mutex> lock(map_mutex_);
    if (points) map_.add(*v);
    if (v->lens_height > 0) map_.drove(pose, v->lens_height, shaking);
}

float GroundWatch::perSecond(Time t) const {
    const std::lock_guard<std::mutex> lock(mutex_);
    if (looks_.size() < 2 || t - looks_.back() > kCount) return 0;
    return static_cast<float>(static_cast<double>(looks_.size() - 1) / std::max(0.1, looks_.back() - looks_.front()));
}

void GroundWatch::work(const std::string& model, int threads) {
    ready_ = reader_.load(model, threads);
    if (!ready_) return;
    Image image;
    for (;;) {
        float horizon;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            busy_ = false;
            wake_.wait(lock, [this] { return full_ || ending_; });
            if (ending_) return;
            std::swap(image, image_);
            horizon = horizon_;
            full_ = false;
            busy_ = true;
        }
        GroundLook seen;
        read(image, horizon, seen);
        if (seen.kind.empty() && seen.depth.empty()) continue;
        for (int i = 0; i < 20 && !enter(seen); ++i) {      // SLAM may be slower with that picture than the network
            std::unique_lock<std::mutex> lock(mutex_);
            if (wake_.wait_for(lock, std::chrono::milliseconds(25), [this] { return ending_; })) return;
        }
    }
}

} // namespace miles::offroad
