#include "recorder.hpp"
#include "miles/log.hpp"
#include <chrono>

namespace miles {
namespace {
constexpr auto   kRhythm   = std::chrono::milliseconds(200);
constexpr size_t kMaxQueue = 20000;              ///< About a minute; more means the storage hangs
} // namespace

bool Recorder::start(const std::string& path, const std::string& info_json) {
    const std::lock_guard<std::mutex> hold(control_);
    if (running_ || !writer_.open(path, info_json)) return false;
    queue_.clear();
    stopping_ = lost_ = false;
    thread_ = std::thread([this] { work(); });
    running_ = true;
    return true;
}

bool Recorder::stop() {
    const std::lock_guard<std::mutex> hold(control_);
    if (!running_) return false;
    running_ = false;
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        stopping_ = true;
    }
    wake_.notify_one();
    thread_.join();
    return writer_.close() && !lost_;
}

void Recorder::add(Item item) {
    if (!running_) return;
    const std::lock_guard<std::mutex> lock(mutex_);
    if (queue_.size() < kMaxQueue) queue_.push_back(std::move(item));
    else if (!lost_) { lost_ = true; logError("trip: storage too slow, data lost"); }
}

void Recorder::work() {
    std::vector<Item> batch;
    std::unique_lock<std::mutex> lock(mutex_);
    for (bool last = false; !last;) {
        last = wake_.wait_for(lock, kRhythm, [this] { return stopping_; });
        batch.swap(queue_);
        lock.unlock();
        for (const Item& item : batch) {
            if (const auto* s = std::get_if<LiveState>(&item)) writer_.state(*s);
            else if (const auto* g = std::get_if<GpsFix>(&item)) writer_.gps(*g);
            else if (const auto* i = std::get_if<InertialSample>(&item)) writer_.imu(i->t, i->accel, i->gyro);
            else if (const auto* p = std::get_if<PressureSample>(&item)) writer_.pressure(p->t, p->hpa);
        }
        batch.clear();
        lock.lock();
    }
}

} // namespace miles
