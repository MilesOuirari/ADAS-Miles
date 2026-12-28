#include "net_watched.hpp"
#include "miles/log.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace miles {
namespace {

// Largest accepted difference to the CPU (root of the mean square over one map), measured in docs/acceleration.md.
// Chips round in other places, most of all with 8 bits, and stay well below; a chip that is wrong is far above.
constexpr float kShare = 0.05f, kFloor = 0.003f;          ///< Float files: share of the size of the numbers, and a little more
constexpr float kByteShare = 0.3f, kByteSteps = 3.0f;     ///< 8-bit files: share of the size, and steps of the output

constexpr auto kOthers = Watched::Wait(60000);            ///< An earlier drive or the trial may still be preparing the network

float since(std::chrono::steady_clock::time_point t) {
    return std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t).count();
}

} // namespace

struct Watched::Shared {
    enum class Work : uint8_t { NONE, RUN, QUIT };

    std::mutex lock;
    std::condition_variable changed;
    State state = State::OPENING;
    Work  work = Work::NONE;
    bool  good = false, gone = false;
    float open_ms = 0, first_ms = 0;
    std::string problem;
    std::unique_ptr<Runner> runner;
    std::vector<std::vector<float>> in, out;

    void live(const std::string& path, Way way, int threads, const NetHost& host) {
        std::unique_lock<std::mutex> hold(lock, std::defer_lock);
        std::string why;
        std::unique_ptr<Runner> r;
        const NetState memory(path, host);
        std::unique_ptr<NetWitness> witness;
        {
            const NetGuard guard(memory.guardFile(way), kOthers);
            const auto begin = std::chrono::steady_clock::now();
            r = guard.standing() ? openRunner(path, way, threads, host, why) : nullptr;
            if (!guard.standing()) why = guard.busy() ? kBusy : "the state folder cannot be written";
            open_ms = since(begin);
            if (r) {
                bool fits = in.size() == r->inputs.size();
                for (size_t i = 0; fits && i < in.size(); ++i) fits = in[i].size() == r->inputs[i].size();
                out.resize(r->outputs.size());
                for (size_t i = 0; i < out.size(); ++i) out[i].resize(r->outputs[i].size());
                const auto first = std::chrono::steady_clock::now();
                if (!fits) why = "other inputs than expected";
                else if (!r->run(in, out)) why = "the first pass failed";
                first_ms = since(first);
                if (!why.empty()) r.reset();
            }
            if (r) witness = std::make_unique<NetWitness>(memory.crashFile(way));
        }
        hold.lock();
        runner = std::move(r);
        problem = why;
        state = runner ? State::READY : State::FAILED;
        changed.notify_all();
        while (runner) {
            changed.wait(hold, [&] { return work != Work::NONE; });
            if (work == Work::QUIT) break;
            hold.unlock();
            const bool ok = runner->run(in, out);
            hold.lock();
            good = ok;
            if (work == Work::RUN) work = Work::NONE;
            changed.notify_all();
        }
        hold.unlock();
        runner.reset();                                  // may take its time in the driver
        witness.reset();
        hold.lock();
        gone = true;
        changed.notify_all();
    }
};

Watched::Watched(const std::string& path, Way way, int threads, const NetHost& host, std::vector<std::vector<float>> sample)
    : shared_(std::make_shared<Shared>()), way_(way) {
    shared_->in = std::move(sample);
    std::thread([s = shared_, path, way, threads, host] { s->live(path, way, threads, host); }).detach();
}

Watched::~Watched() {
    std::unique_lock<std::mutex> hold(shared_->lock);
    const bool idle = shared_->state != State::OPENING && shared_->work == Shared::Work::NONE;
    shared_->work = Shared::Work::QUIT;
    shared_->changed.notify_all();
    if (idle) shared_->changed.wait_for(hold, Wait(500), [&] { return shared_->gone; });
}

Watched::State Watched::state() const {
    const std::lock_guard<std::mutex> hold(shared_->lock);
    return shared_->state;
}

bool Watched::waitOpen(Wait limit) const {
    std::unique_lock<std::mutex> hold(shared_->lock);
    shared_->changed.wait_for(hold, limit, [&] { return shared_->state != State::OPENING; });
    return shared_->state == State::READY;
}

std::string Watched::problem() const {
    const std::lock_guard<std::mutex> hold(shared_->lock);
    return shared_->problem;
}

float Watched::openMs() const {
    const std::lock_guard<std::mutex> hold(shared_->lock);
    return shared_->open_ms;
}

float Watched::firstMs() const {
    const std::lock_guard<std::mutex> hold(shared_->lock);
    return shared_->first_ms;
}

const Runner& Watched::maps() const { return *shared_->runner; }

bool Watched::run(const std::vector<std::vector<float>>& in, std::vector<std::vector<float>>& out, Wait limit) {
    std::unique_lock<std::mutex> hold(shared_->lock);
    if (shared_->state != State::READY || shared_->work != Shared::Work::NONE) return false;
    for (size_t i = 0; i < in.size(); ++i) std::copy(in[i].begin(), in[i].end(), shared_->in[i].begin());
    shared_->good = false;
    shared_->work = Shared::Work::RUN;
    shared_->changed.notify_all();
    if (!shared_->changed.wait_for(hold, limit, [&] { return shared_->work == Shared::Work::NONE; })) {
        logError("net: %s does not answer", wayName(way_).c_str());
        return false;                                    // work stays RUN: nobody touches the buffers any more
    }
    if (shared_->good) std::swap(out, shared_->out);
    return shared_->good;
}

float answerError(const Runner& maps, const std::vector<std::vector<float>>& answer, const std::vector<std::vector<float>>& cpu) {
    float worst = 0;
    for (size_t m = 0; m < cpu.size(); ++m) {
        double difference = 0, size = 0;
        for (size_t i = 0; i < cpu[m].size(); ++i) {
            const double d = static_cast<double>(answer[m][i]) - static_cast<double>(cpu[m][i]);
            difference += d * d;
            size += static_cast<double>(cpu[m][i]) * static_cast<double>(cpu[m][i]);
        }
        const double n = static_cast<double>(std::max<size_t>(cpu[m].size(), 1));
        const double typical = std::sqrt(size / n);
        const double accepted = maps.steps[m] > 0 ? kByteShare * typical + kByteSteps * maps.steps[m] : kShare * typical + kFloor;
        const double error = std::sqrt(difference / n) / accepted;
        if (!std::isfinite(error)) return 1e6f;
        worst = std::max(worst, static_cast<float>(error));
    }
    return worst;
}

namespace {

/// Blue, green, red of a street with a car seen from behind, 0..255. Networks that know cars must find this one:
/// an empty picture would not show whether a chip can say "car". `kind`: 0 by day, 1 at dusk with the car elsewhere.
std::array<float, 3> street(float u, float v, float aspect, int kind) {
    using Color = std::array<float, 3>;
    Color c = {225 - 18 * v, 225 - 48 * v, 225 - 72 * v};                                   // sky
    if (v > 0.45f) {
        const float width = (v - 0.45f) * 0.9f, side = std::fabs(u - 0.5f) / std::max(width, 0.01f);
        c = side < 1 ? Color{95, 95, 95} : Color{60, 110, 80};
        if (std::fabs(side - 0.33f) < 0.03f) c = {230, 230, 230};
    } else if (std::fabs(u - 0.5f) > 0.3f) {
        const bool window = std::sin(u * 90) > 0.3f && std::sin(v * 60) > 0.2f;
        c = window ? Color{50, 40, 30} : Color{95, 125, 150};
    }
    // The car. x: 1 = half its width, y: upwards from the road in the same unit.
    constexpr float kHalf = 0.09f;
    const float x = std::fabs(u - (kind ? 0.58f : 0.42f)) / kHalf, y = (0.64f - v) / (kHalf * aspect);
    const float roof = 1 - 0.32f * std::clamp((y - 0.85f) / 0.65f, 0.0f, 1.0f);
    if (x < 1.08f && std::fabs(y) < 0.07f) c = {35, 35, 35};                                 // shadow
    if (std::fabs(x - 0.78f) < 0.16f && y > 0 && y < 0.35f) c = {18, 18, 18};                // tyres
    if (y > 0.18f && y < 1.5f && x < roof) {
        c = kind ? Color{45, 45, 165} : Color{170, 60, 40};
        for (float& part : c) part *= 1.15f - 0.35f * x * x - 0.25f * (1 - std::min(y, 1.0f));
        if (y < 0.34f && x < 0.97f) c = {40, 40, 40};                                        // bumper
        if (y > 0.92f && y < 1.4f && x < roof - 0.13f) c = {62, 55, 48};                     // window
        if (y > 0.5f && y < 0.64f && x < 0.3f) c = {235, 235, 235};                          // number plate
        if (y > 0.62f && y < 0.86f && std::fabs(x - 0.84f) < 0.13f) return {35, 30, 215};    // lights
    }
    if (kind) for (float& part : c) part *= 0.45f;
    return c;
}

} // namespace

std::vector<std::vector<float>> testPicture(const std::vector<NetMap>& inputs, int kind) {
    std::vector<std::vector<float>> all;
    for (const NetMap& m : inputs) {
        std::vector<float> p(m.size());
        uint32_t noise = 12345u + static_cast<uint32_t>(kind);
        const auto rows = static_cast<float>(m.rows), columns = static_cast<float>(m.columns);
        for (int y = 0; y < m.rows; ++y) for (int x = 0; x < m.columns; ++x) {
            const auto c = street((static_cast<float>(x) + 0.5f) / columns, (static_cast<float>(y) + 0.5f) / rows, columns / rows, kind);
            noise = noise * 1664525u + 1013904223u;
            const float grain = static_cast<float>(noise >> 28) - 7.5f;
            for (int k = 0; k < m.channels; ++k) {
                const float value = m.channels == 3 ? c[static_cast<size_t>(k)] : 0.1f * c[0] + 0.6f * c[1] + 0.3f * c[2];
                p[static_cast<size_t>((y * m.columns + x) * m.channels + k)] = std::clamp(value + grain, 0.0f, 255.0f);
            }
        }
        all.push_back(std::move(p));
    }
    return all;
}

} // namespace miles
