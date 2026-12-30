#include "scene_worker.hpp"
#include "miles/log.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#if defined(__linux__)
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

namespace miles {
namespace {

constexpr size_t kMostWaiting = 60;       ///< Several seconds of pictures; more means that the network hangs
constexpr double kShare       = 3;        ///< From one look to the next at least this many times its duration: two thirds are rest
constexpr double kTimesOff    = 0.005;    ///< Camera times are not exact [s]

double since(std::chrono::steady_clock::time_point begin) { return std::chrono::duration<double>(std::chrono::steady_clock::now() - begin).count(); }

/// Warnings come first when the processor has not enough time for everything.
void stepBack() {
#if defined(__linux__)
    setpriority(PRIO_PROCESS, static_cast<id_t>(syscall(SYS_gettid)), 10);
#endif
}

/// From the lens to the middle of the car.
std::shared_ptr<const Surroundings> shifted(std::shared_ptr<const Surroundings> s, float right) {
    if (!s || right == 0 || !std::isfinite(right)) return s;
    auto out = std::make_shared<Surroundings>(*s);
    out->u += right * std::sin(static_cast<double>(s->turned));
    out->v -= right * std::cos(static_cast<double>(s->turned));
    if (out->ground) {
        auto g = std::make_shared<GroundMap>(*out->ground);
        g->y += right;
        out->ground = std::move(g);
    }
    for (Thing& o : out->things) o.y += right;
    for (RoadArm& a : out->arms) a.y += right;
    for (RoadEdge* e : {&out->left, &out->right}) for (RoadEdge::Point& p : e->points) p.y += right;
    return out;
}

} // namespace

SceneWorker::~SceneWorker() {
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        stop_ = true;
        jobs_.clear();
    }
    wake_.notify_all();
    if (thread_.joinable()) thread_.join();
}

void SceneWorker::open(const std::string& model_path, int threads) {
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        if (thread_.joinable() && model_path == path_ && (ready_ || load_ || model_path.empty())) return;
        path_ = model_path;
        threads_ = threads;
        load_ = true;
        ready_ = false;
        if (!thread_.joinable()) thread_ = std::thread([this] { work(); });
    }
    wake_.notify_all();
}

bool SceneWorker::wantsPicture(Time t, double interval) const {
    const std::lock_guard<std::mutex> lock(mutex_);
    return ready_ && !picture_out_ && !closeup_out_ && (t < last_look_ || t >= last_look_ + std::max(interval, rest()) - kTimesOff) &&
        (t < last_close_ || t >= last_close_ + rest() - kTimesOff);
}

void SceneWorker::add(Moment moment, Image* picture) {
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        if (!thread_.joinable() || stop_) return;
        const bool take = picture && ready_ && !picture_out_;
        if (take) {
            std::swap(*picture, picture_);
            picture_out_ = true;
            last_look_ = moment.t;
        }
        // The movement between two moments is known from both ends, so one in between may be left out.
        if (jobs_.size() >= kMostWaiting) jobs_.erase(jobs_.begin() + (jobs_.front().picture ? 1 : 0));
        jobs_.push_back({std::move(moment), take, life_});
    }
    wake_.notify_one();
}

/// The caller holds the lock.
bool SceneWorker::takesCloseup(Time t) const {
    return ready_ && !stop_ && !closeup_out_ && (t < last_close_ || t >= last_close_ + rest() - kTimesOff);
}

int SceneWorker::width(Time t) const {
    const std::lock_guard<std::mutex> lock(mutex_);
    return takesCloseup(t) ? width_ : 0;
}

bool SceneWorker::ask(Closeup closeup) {
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        if (!takesCloseup(closeup.t) || !closeup.track) return false;
        closeup_out_ = true;
        last_close_ = closeup.t;
        closeup_ = std::move(closeup);
    }
    wake_.notify_one();
    return true;
}

std::vector<SceneWorker::Answer> SceneWorker::answers() {
    const std::lock_guard<std::mutex> lock(mutex_);
    std::vector<Answer> out;
    out.swap(answers_);
    return out;
}

std::shared_ptr<const Surroundings> SceneWorker::current() const {
    const std::lock_guard<std::mutex> lock(mutex_);
    return result_;
}

void SceneWorker::clear() {
    const std::lock_guard<std::mutex> lock(mutex_);
    ++life_;
    if (!jobs_.empty() && std::any_of(jobs_.begin(), jobs_.end(), [](const Job& j) { return j.picture; })) picture_out_ = false;
    jobs_.clear();
    if (closeup_.track) closeup_out_ = false;
    closeup_ = Closeup();
    answers_.clear();
    result_.reset();
    last_look_ = last_close_ = -1e18;
}

void SceneWorker::settle() {
    std::unique_lock<std::mutex> lock(mutex_);
    settled_ = true;
    if (thread_.joinable()) idle_.wait(lock, [this] { return jobs_.empty() && !closeup_.track && !working_ && !load_; });
}

void SceneWorker::work() {
    stepBack();
    std::unique_lock<std::mutex> lock(mutex_);
    for (;;) {
        if (jobs_.empty() && !closeup_.track && !load_) idle_.notify_all();
        wake_.wait(lock, [this] { return stop_ || load_ || closeup_.track || !jobs_.empty(); });
        if (stop_) return;
        if (load_) { load(lock); continue; }
        if (closeup_.track) { lookClose(lock); continue; }
        const Job job = std::move(jobs_.front());
        jobs_.pop_front();
        working_ = true;
        look(job, lock);
        working_ = false;
    }
}

void SceneWorker::load(std::unique_lock<std::mutex>& lock) {
    const std::string path = path_;
    const int threads = threads_;
    lock.unlock();
    const bool ok = !path.empty() && reader_.load(path, threads);
    if (!ok && !path.empty()) logError("engine: no scene network, the street around stays unknown");
    lock.lock();
    if (path != path_) return;            // another one was asked for in the meantime
    load_ = false;
    ready_ = ok;
    width_ = reader_.width();
    pass_ = 0;
}

double SceneWorker::rest() const { return settled_ ? 0 : kShare * pass_; }
void   SceneWorker::took(double seconds) { pass_ = pass_ <= 0 ? seconds : pass_ + 0.3 * (seconds - pass_); }

void SceneWorker::lookClose(std::unique_lock<std::mutex>& lock) {
    Answer a;
    a.of = std::move(closeup_);
    closeup_ = Closeup();
    const unsigned life = life_;
    working_ = true;
    lock.unlock();
    const auto begin = std::chrono::steady_clock::now();
    const bool ok = reader_.run(a.of.cut, a.look);
    const double seconds = since(begin);
    a.of.cut = Image();
    lock.lock();
    took(seconds);
    working_ = closeup_out_ = false;
    if (ok && life == life_) answers_.push_back(std::move(a));
}

void SceneWorker::look(const Job& job, std::unique_lock<std::mutex>& lock) {
    lock.unlock();
    if (map_life_ != job.life) { map_.reset(); map_life_ = job.life; }
    SceneLook seen;
    double seconds = 0;
    if (job.picture) {
        const auto begin = std::chrono::steady_clock::now();
        if (!reader_.run(picture_, seen)) seen = {};
        seconds = since(begin);
    }
    seen.lights = job.moment.lights;
    const Moment& m = job.moment;
    map_.update(m.t, m.cam, m.pose, m.ego, m.lanes, m.tracks, seen);
    std::shared_ptr<const Surroundings> result = shifted(map_.current(), m.lens_offset);
    lock.lock();
    if (job.picture) {
        picture_out_ = false;
        took(seconds);
    }
    if (job.life == life_) result_ = std::move(result);
}

} // namespace miles
