#include "net_watched.hpp"
#include "miles/log.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <deque>
#include <mutex>
#include <thread>
#include <unistd.h>

namespace miles {
namespace {

using Clock = std::chrono::steady_clock;
using Maps = std::vector<std::vector<float>>;

constexpr float kSlower = 1.3f;                ///< A chip that needs this much longer than the next one is left
constexpr size_t kPasses = 30;                 ///< Passes for the typical time
constexpr auto kAnswer = Watched::Wait(500);   ///< During the drive: then the CPU takes over
constexpr auto kPatience = Watched::Wait(120000), kFirstAnswer = Watched::Wait(5000);      ///< During the trial

std::mutex host_lock;
NetHost    the_host;
OpenRunner replacement;

float since(Clock::time_point t) { return std::chrono::duration<float, std::milli>(Clock::now() - t).count(); }

float median(std::vector<float> v) {
    if (v.empty()) return 0;
    const auto middle = v.begin() + static_cast<std::ptrdiff_t>(v.size() / 2);
    std::nth_element(v.begin(), middle, v.end());
    return *middle;
}

Maps buffers(const std::vector<NetMap>& maps) {
    Maps b;
    for (const NetMap& m : maps) b.emplace_back(m.size());
    return b;
}

/// Chips calculate with 16 bits, where large numbers have no place.
bool finite(const Maps& maps) {
    float zero = 0;
    for (const auto& m : maps) for (const float v : m) zero += v * 0;
    return zero == 0;
}

int position(const std::vector<NetMap>& maps, const std::string& name) {
    for (size_t i = 0; i < maps.size(); ++i) if (maps[i].name == name) return static_cast<int>(i);
    return -1;
}

bool sameMaps(const std::vector<NetMap>& a, const std::vector<NetMap>& b) {
    return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const NetMap& x, const NetMap& y) {
        return x.name == y.name && x.rows == y.rows && x.columns == y.columns && x.channels == y.channels;
    });
}

std::string fileName(const std::string& path) {
    const size_t slash = path.find_last_of('/');
    return path.substr(slash == std::string::npos ? 0 : slash + 1);
}

/// What is known about the chips up to `highest`.
std::vector<Known> allowed(const std::string& path, const NetHost& host, Chip highest) {
    std::vector<Known> known = NetState(path, host).load();
    known.erase(std::remove_if(known.begin(), known.end(), [&](const Known& k) { return k.way.chip > highest; }), known.end());
    return known;
}

/// Where a network writes down how it is doing.
struct Board {
    static constexpr float kCounted = 2;       ///< [s] over which passes are counted
    std::mutex lock;
    NetStatus  status;
    std::deque<Clock::time_point> runs;

    void note(Way way, float ms) {
        const std::lock_guard<std::mutex> hold(lock);
        status.way = wayName(way);
        status.ms = ms;
        runs.push_back(Clock::now());
        forgetOld();
    }
    NetStatus read() {
        const std::lock_guard<std::mutex> hold(lock);
        forgetOld();
        NetStatus s = status;
        s.per_second = static_cast<float>(runs.size()) / kCounted;
        return s;
    }
    void forgetOld() { while (!runs.empty() && since(runs.front()) > 1000 * kCounted) runs.pop_front(); }
};
std::mutex boards_lock;
std::vector<std::weak_ptr<Board>> boards;

} // namespace

std::vector<NetStatus> netStatus() {
    std::vector<NetStatus> all;
    const std::lock_guard<std::mutex> hold(boards_lock);
    for (const auto& b : boards) if (const auto board = b.lock()) all.push_back(board->read());
    return all;
}

const char* chipName(Chip chip) { return chip == Chip::NPU ? "NPU" : chip == Chip::GPU ? "GPU" : "CPU"; }

void setNetHost(const NetHost& host) {
    const std::lock_guard<std::mutex> hold(host_lock);
    the_host = host;
}

NetHost netHost() {
    const std::lock_guard<std::mutex> hold(host_lock);
    return the_host;
}

void replaceRunner(OpenRunner open) {
    const std::lock_guard<std::mutex> hold(host_lock);
    replacement = std::move(open);
}

std::unique_ptr<Runner> openRunner(const std::string& path, Way way, int threads, const NetHost& host, std::string& problem) {
    OpenRunner other;
    {
        const std::lock_guard<std::mutex> hold(host_lock);
        other = replacement;
    }
    // A driver gets one network at a time to prepare. If it hangs, the other chip does not have to wait for it.
    static std::mutex preparing[3];
    std::unique_lock<std::mutex> alone(preparing[static_cast<size_t>(way.chip)], std::defer_lock);
    if (way.chip != Chip::CPU) alone.lock();
    return other ? other(path, way, threads, host, problem) : openLiteRt(path, way, threads, host, problem);
}

struct Net::Impl {
    std::string path;
    int threads = 1;
    NetHost host;
    std::vector<Known> known;
    std::vector<NetMap> inputs, outputs;
    Maps in, out;

    std::unique_ptr<Runner>  cpu;              // open while the fast chip prepares itself or if there is none
    Way                      cpu_way;
    std::unique_ptr<Watched> fast, coming;     // `coming` opens in the background
    bool promised = false;                     // a fast chip was called at some time
    std::deque<float> times;
    size_t passes = 0;
    std::shared_ptr<Board> board = std::make_shared<Board>();

    bool openCpu() {
        std::string problem;
        const Known* k = nullptr;
        for (const Known& o : known) if (o.way.chip == Chip::CPU && o.problem.empty() && o.ms > 0 && (!k || o.ms < k->ms)) k = &o;
        // Before the first trial nothing is known, but with 8 bits every CPU is two to four times faster.
        cpu_way = k ? k->way : Way{Chip::CPU, access(netFile(path, true).c_str(), R_OK) == 0};
        cpu = openRunner(path, cpu_way, threads, host, problem);
        if (!cpu && cpu_way.bytes) {
            forbid(cpu_way);
            cpu_way = Way{};
            cpu = openRunner(path, cpu_way, threads, host, problem);
        }
        if (!cpu) logError("net: cannot open %s (%s)", path.c_str(), problem.c_str());
        return cpu != nullptr;
    }

    void forbid(Way way) {
        known.erase(std::remove_if(known.begin(), known.end(), [&](const Known& k) { return k.way == way; }), known.end());
    }

    /// Prepares the best chip in the background if it is not the one at work.
    void callBest() {
        const Known* best = bestWay(known);
        if (!best || best->way.chip == Chip::CPU || (fast && fast->way() == best->way)) return;
        coming = std::make_unique<Watched>(path, best->way, threads, host, testPicture(inputs, 0));
        promised = true;
    }

    void welcome() {
        if (!coming || coming->state() == Watched::State::OPENING) return;
        if (coming->state() == Watched::State::READY && sameMaps(coming->maps().inputs, inputs) && sameMaps(coming->maps().outputs, outputs)) {
            logInfo("net: %s now on %s", path.c_str(), wayName(coming->way()).c_str());
            fast = std::move(coming);
            cpu.reset();
            forgetTimes();
            return;
        }
        logError("net: %s cannot be used (%s)", wayName(coming->way()).c_str(), coming->problem().c_str());
        forbid(coming->way());
        coming.reset();
        callBest();
    }

    void forgetTimes() { times.clear(); passes = 0; }
    Way  way() const { return fast ? fast->way() : cpu_way; }
    float ms() const { return median({times.begin(), times.end()}); }

    /// Hot phones slow down their chips by different amounts.
    void watchTime() {
        if (++passes % kPasses != 0 || !fast || coming) return;
        const Way now = fast->way();
        const float ms = this->ms();
        std::vector<Known> others = known;
        others.erase(std::remove_if(others.begin(), others.end(), [&](const Known& k) { return k.way == now; }), others.end());
        const Known* next = bestWay(others);
        if (!next || ms < kQuick || ms < kSlower * next->ms) return;
        logInfo("net: %s has become slow (%.1f ms)", wayName(now).c_str(), static_cast<double>(ms));
        const Way to = next->way;
        forbid(now);
        if (to.chip != Chip::CPU) { callBest(); return; }
        if (openCpu()) { fast.reset(); forgetTimes(); }
    }

    bool pass() {
        const auto begin = Clock::now();
        const bool good = fast ? fast->run(in, out, kAnswer) : cpu && cpu->run(in, out);
        if (!good || !finite(out)) return false;
        times.push_back(since(begin));
        if (times.size() > kPasses) times.pop_front();
        board->note(way(), ms());
        return true;
    }
};

Net::Net() = default;
Net::~Net() = default;
Net::Net(Net&&) noexcept = default;
Net& Net::operator=(Net&&) noexcept = default;

bool Net::open(const std::string& path, int threads, Chip highest) {
    auto n = std::make_unique<Impl>();
    n->path = path;
    n->threads = std::clamp(threads, 1, 8);
    n->host = netHost();
    n->known = allowed(path, n->host, highest);
    impl_.reset();
    if (!n->openCpu()) return false;
    n->inputs = n->cpu->inputs;
    n->outputs = n->cpu->outputs;
    n->in = buffers(n->inputs);
    n->out = buffers(n->outputs);
    n->callBest();
    n->board->status = {fileName(path), wayName(n->cpu_way), 0, 0};
    {
        const std::lock_guard<std::mutex> hold(boards_lock);
        boards.erase(std::remove_if(boards.begin(), boards.end(), [](const auto& b) { return b.expired(); }), boards.end());
        boards.push_back(n->board);
    }
    impl_ = std::move(n);
    return true;
}

bool Net::loaded() const { return impl_ != nullptr; }

const std::vector<NetMap>& Net::inputs() const {
    static const std::vector<NetMap> none;
    return impl_ ? impl_->inputs : none;
}

const std::vector<NetMap>& Net::outputs() const {
    static const std::vector<NetMap> none;
    return impl_ ? impl_->outputs : none;
}

int Net::input(const std::string& name) const { return position(inputs(), name); }
int Net::output(const std::string& name) const { return position(outputs(), name); }

float* Net::in(int i) { return impl_->in[static_cast<size_t>(i)].data(); }
const float* Net::out(int i) const { return impl_->out[static_cast<size_t>(i)].data(); }

bool Net::run() {
    if (!impl_) return false;
    Impl& n = *impl_;
    n.welcome();
    if (!n.fast && !n.cpu && !n.openCpu()) return false;       // there was no memory for it the last time
    if (n.pass()) { n.watchTime(); return true; }
    if (!n.fast) return false;
    logError("net: %s failed, the CPU takes over", wayName(n.fast->way()).c_str());
    n.forbid(n.fast->way());
    n.fast.reset();
    n.forgetTimes();
    if (!n.openCpu()) return false;
    n.callBest();
    return n.pass();
}

bool Net::waits() {
    if (!impl_) return false;
    impl_->welcome();
    return impl_->promised && !impl_->fast;
}

Chip Net::chip() const { return impl_ ? impl_->way().chip : Chip::CPU; }

float Net::milliseconds() const { return impl_ ? impl_->ms() : 0.0f; }

// ------------------------------------------------------------ trial

namespace {

struct Pictures { Maps in[2], cpu[2]; };       ///< Two pictures and the answers of the CPU

/// The CPU answers for one of the two files; they are the measure for the other chips.
bool askCpu(Runner& cpu, Pictures& p) {
    for (int i = 0; i < 2; ++i) {
        p.in[i] = testPicture(cpu.inputs, i);
        p.cpu[i] = buffers(cpu.outputs);
        if (!cpu.run(p.in[i], p.cpu[i])) return false;
    }
    return true;
}

/// Works for some seconds. The time that counts is that of the second half, when the phone is warm.
template <typename Pass>
bool work(Known& k, float seconds, const std::function<bool()>& stop, Pass pass) {
    constexpr size_t kLeast = 10;
    std::vector<float> times;
    const auto begin = Clock::now();
    while (times.size() < kLeast || since(begin) < seconds * 1000) {
        if (stop && stop()) return false;
        const auto t = Clock::now();
        if (!pass(times.size())) { k.problem = "failed at pass " + std::to_string(times.size() + 1); return true; }
        times.push_back(since(t));
    }
    k.ms = median({times.begin() + static_cast<std::ptrdiff_t>(times.size() / 2), times.end()});
    return true;
}

/// Opens the network on a fast chip, compares its answers and measures its time. False if stopped.
bool tryChip(const std::string& path, Way way, int threads, const NetHost& host, const Runner& cpu, const Pictures& p,
             float seconds, const std::function<bool()>& stop, Known& k) {
    Watched chip(path, way, threads, host, p.in[0]);
    if (!chip.waitOpen(kPatience)) {
        k.problem = chip.state() == Watched::State::FAILED ? chip.problem() : "does not answer";
        return true;
    }
    k.open_ms = chip.openMs();
    k.first_ms = chip.firstMs();
    Maps out = buffers(cpu.outputs);
    const auto compare = [&](int i) {
        if (!chip.run(p.in[i], out, kFirstAnswer)) { k.problem = "does not answer"; return; }
        k.error = std::max(k.error, answerError(cpu, out, p.cpu[i]));
        if (!(k.error <= 1)) k.problem = "gives another answer than the CPU";
    };
    compare(0);
    if (k.problem.empty()) compare(1);
    if (k.problem.empty() && !work(k, seconds, stop, [&](size_t i) { return chip.run(p.in[i % 2], out, kAnswer); })) return false;
    if (k.problem.empty()) compare(0);                 // still right when it is warm?
    return true;
}

/// Not worth a trial?
bool spared(const std::vector<Known>& known, Way way) {
    if (way.chip != Chip::CPU && cpuIsEnough(known)) return true;
    // 8 bits on the NPU are only a second chance if the float file is not quick there.
    const Known* exact = find(known, {Chip::NPU, false});
    return way == Way{Chip::NPU, true} && exact && exact->problem.empty() && exact->ms <= kQuick;
}

std::vector<NetTrial::Result> tell(const std::string& path, const std::vector<Known>& known) {
    const Known* best = bestWay(known);
    std::vector<NetTrial::Result> all;
    for (const Known& k : known)
        all.push_back({fileName(path), wayName(k.way), k.problem, &k == best, k.open_ms, k.first_ms, k.ms, k.error});
    return all;
}
} // namespace

bool NetTrial::needed(const std::string& path) {
    const NetHost host = netHost();
    if (host.state_dir.empty() || access(host.state_dir.c_str(), W_OK) != 0) return false;     // nothing would be remembered
    const std::vector<Known> known = NetState(path, host).load();
    const std::vector<Way> ways = possibleWays(path, host);
    return std::any_of(ways.begin(), ways.end(), [&](const Way& w) { return !find(known, w) && !spared(known, w); });
}

std::vector<NetTrial::Result> NetTrial::results(const std::string& path) { return tell(path, NetState(path, netHost()).load()); }

void NetTrial::forget(const std::string& path) { NetState(path, netHost()).forget(); }

std::vector<NetTrial::Result> NetTrial::run(const std::string& path, int threads, float seconds, bool all,
                                            const std::function<bool()>& stop) {
    const NetHost host = netHost();
    const NetState state(path, host);
    std::vector<Known> known = state.load();
    Pictures pictures[2];
    std::unique_ptr<Runner> cpu[2];

    for (const Way& way : possibleWays(path, host)) {
        if (find(known, way) || (!all && spared(known, way))) continue;
        if (stop && stop()) break;
        Known k;
        k.way = way;
        const size_t file = way.bytes ? 1 : 0;
        bool finished = true;
        if (!cpu[file]) {
            const auto begin = Clock::now();
            std::string why;
            cpu[file] = openRunner(path, {Chip::CPU, way.bytes}, threads, host, why);
            const float open_ms = since(begin);
            if (!cpu[file] || !askCpu(*cpu[file], pictures[file])) k.problem = why.empty() ? "the CPU gives no answer" : why;
            if (way.chip == Chip::CPU) k.open_ms = open_ms;
        }
        Pictures& p = pictures[file];
        if (k.problem.empty() && way.chip == Chip::CPU) {
            Maps out = buffers(cpu[file]->outputs);
            const auto begin = Clock::now();
            if (!cpu[file]->run(p.in[0], out)) k.problem = "the first pass failed";
            k.first_ms = since(begin);
            if (k.problem.empty()) finished = work(k, seconds, stop, [&](size_t i) { return cpu[file]->run(p.in[i % 2], out); });
        } else if (k.problem.empty()) {
            finished = tryChip(path, way, threads, host, *cpu[file], p, seconds, stop, k);
            // It worked at first: something may have disturbed it, for example another app.
            if (finished && !k.problem.empty() && k.first_ms > 0) {
                k = {};
                k.way = way;
                finished = tryChip(path, way, threads, host, *cpu[file], p, seconds, stop, k);
            }
        }
        if (!finished) break;
        if (k.problem == kBusy) continue;                          // the next trial finds it free
        logInfo("net: %s on %s: %.1f ms %s", path.c_str(), wayName(way).c_str(), static_cast<double>(k.ms), k.problem.c_str());
        known.push_back(k);
        state.save(known);
    }

    return tell(path, known);
}

std::vector<NetStatus> NetTrial::together(const std::vector<NetLoad>& loads, int threads, float seconds, const std::function<bool()>& stop) {
    using std::this_thread::sleep_for;
    using Wait = std::chrono::milliseconds;
    constexpr float kPrepare = 60000;
    std::atomic<size_t> preparing{loads.size()}, working{loads.size()};
    std::atomic<bool> stopped{false};

    const auto work = [&](const NetLoad& load) -> NetStatus {
        Net net;
        bool good = load.per_second > 0 && net.open(load.path, load.highest == Chip::CPU ? 1 : threads, load.highest);
        if (good) {
            const Maps street = testPicture(net.inputs(), 0);
            for (size_t i = 0; i < street.size(); ++i) std::copy(street[i].begin(), street[i].end(), net.in(static_cast<int>(i)));
            // The CPU works until the chosen chip is prepared.
            const std::vector<Known> known = allowed(load.path, netHost(), load.highest);
            const Known* best = bestWay(known);
            for (const auto begin = Clock::now(); good && best && net.chip() != best->way.chip && since(begin) < kPrepare && !stopped; sleep_for(Wait(20)))
                good = net.run();
        }
        // The clock starts when all of them are ready.
        for (--preparing; preparing > 0 && !stopped;) sleep_for(Wait(5));
        const auto start = Clock::now();
        const auto step = std::chrono::duration_cast<Clock::duration>(std::chrono::duration<float>(1 / std::max(load.per_second, 0.1f)));
        size_t passes = 0;
        for (auto next = start; good && !stopped && since(start) < seconds * 1000; ++passes) {
            good = net.run();
            next = std::max(next + step, Clock::now() - step);         // what is missed is not made up for
            std::this_thread::sleep_until(next);
        }
        if (!good || passes == 0) return {};
        NetStatus s;
        for (const NetStatus& o : netStatus()) if (o.net == fileName(load.path)) s = o;
        s.per_second = 1000 * static_cast<float>(passes) / since(start);
        return s;
    };

    std::vector<NetStatus> results(loads.size());
    std::vector<std::thread> workers;
    for (size_t i = 0; i < loads.size(); ++i) workers.emplace_back([&, i] {
        results[i] = work(loads[i]);
        --working;
    });
    while (working > 0) {
        if (stop && stop()) stopped = true;
        sleep_for(Wait(20));
    }
    for (std::thread& w : workers) w.join();
    results.erase(std::remove_if(results.begin(), results.end(), [](const NetStatus& s) { return s.net.empty(); }), results.end());
    return results;
}

} // namespace miles
