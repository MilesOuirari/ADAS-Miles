#include "net_watched.hpp"
#include "miles/log.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <deque>
#include <fstream>
#include <mutex>
#include <optional>
#include <thread>
#include <unistd.h>

namespace miles {
namespace {

using Clock = std::chrono::steady_clock;
using Maps = std::vector<std::vector<float>>;

constexpr float kSlower = 1.3f;                ///< A chip that needs this much longer than the next one is left
constexpr size_t kPasses = 30;                 ///< Passes for the typical time
constexpr auto kAnswer = Watched::Wait(500);   ///< During the drive: then the CPU takes over
constexpr auto kFirstAnswer = Watched::Wait(5000);         ///< During the trial
constexpr int  kReturns = 3;                   ///< Most returns to a chip per network and drive
constexpr int  kProbes = 10;                   ///< Passes that show how quick a chip is that comes back

std::mutex host_lock;
NetHost    the_host;
OpenRunner replacement;
std::atomic<bool> careful{false};
std::atomic<int64_t> cool_since{0};            ///< Ticks of the clock, 0 = the phone is not cool

float since(Clock::time_point t) { return std::chrono::duration<float, std::milli>(Clock::now() - t).count(); }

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

/// What is known about the chips up to `highest`, without those that hang at the moment.
std::vector<Known> allowed(const std::string& path, const NetHost& host, Chip highest) {
    const NetState state(path, host);
    const Chip most = careful ? Chip::CPU : highest;
    std::vector<Known> known = state.load();
    known.erase(std::remove_if(known.begin(), known.end(), [&](const Known& k) {
        return k.way.chip > most || NetHang::now(state.hangFile(k.way));
    }), known.end());
    return known;
}

/// Since when the phone is cool, null if it is not.
std::optional<Clock::time_point> coolSince() {
    const int64_t ticks = cool_since;
    return ticks == 0 ? std::nullopt : std::optional(Clock::time_point(Clock::duration(ticks)));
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

NetTimes& netTimes() {
    static NetTimes times;
    return times;
}

void setPhoneCool(bool cool) {
    int64_t before = cool_since;
    if (cool != (before != 0)) cool_since = cool ? Clock::now().time_since_epoch().count() : 0;
}

void setNetsCareful(bool yes) { careful = yes; }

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
    return other ? other(path, way, threads, host, problem) : openLiteRt(path, way, threads, host, problem);
}

struct Net::Impl {
    std::string path;
    int threads = 1;
    NetHost host;
    std::vector<Known> known;
    std::vector<NetMap> inputs, outputs;
    Maps in, out;

    /// The CPU gets the network ready while the chip that has become slow still works.
    struct Relief {
        std::atomic<bool> done{false};
        std::unique_ptr<Runner> runner;
        Way way;
    };
    /// A chip that was too slow. It may have been the heat.
    struct Resting { Known chip; Clock::time_point since; };

    std::unique_ptr<Runner>  cpu;              // open while the fast chip prepares itself or if there is none
    Way                      cpu_way;
    std::unique_ptr<Watched> fast, coming;     // `coming` opens in the background
    std::shared_ptr<Relief>  relief;
    std::vector<Resting>     resting;
    int  returns = 0;
    bool returning = false;                    // `coming` is one of those that rested
    bool promised = false;                     // a fast chip was called at some time
    std::deque<float> times;
    size_t passes = 0;
    std::shared_ptr<Board> board = std::make_shared<Board>();

    Way bestOnCpu() const {
        const Known* k = nullptr;
        for (const Known& o : known) if (o.way.chip == Chip::CPU && o.problem.empty() && o.ms > 0 && (!k || o.ms < k->ms)) k = &o;
        // Before the first trial nothing is known, but with 8 bits every CPU is two to four times faster.
        return k ? k->way : Way{Chip::CPU, access(netFile(path, true).c_str(), R_OK) == 0};
    }

    bool openCpu() {
        std::string problem;
        cpu_way = bestOnCpu();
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

    /// Not used for now, but it may come back when the phone is cool.
    void rest(Way way) {
        if (const Known* k = find(known, way)) resting.push_back({*k, Clock::now()});
        forbid(way);
    }

    /// Prepares the best chip in the background if it is not the one at work.
    void callBest(bool comes_back = false) {
        const Known* best = bestWay(known);
        if (!best || best->way.chip == Chip::CPU || (fast && fast->way() == best->way)) return;
        coming = std::make_unique<Watched>(path, best->way, threads, host, testPicture(inputs, 0), Watched::Wish{comes_back ? kProbes : 0, false});
        returning = comes_back;
        promised = true;
    }

    /// Takes the present chip away without waiting for its driver: the next picture is already there.
    void leaveChip() {
        Watched::leave(std::move(fast));
        fast.reset();
        forgetTimes();
    }

    void welcome() {
        if (relief && relief->done) {
            const std::shared_ptr<Relief> r = std::move(relief);
            relief.reset();
            if (r->runner && fast && !coming) {
                leaveChip();
                cpu = std::move(r->runner);
                cpu_way = r->way;
                logInfo("net: %s now on %s", path.c_str(), wayName(cpu_way).c_str());
            }
        }
        if (!coming) return;
        const Way way = coming->way();
        if (coming->state() == Watched::State::OPENING) {
            if (!coming->overdue()) return;
            logError("net: %s does not come back while it prepares %s", wayName(way).c_str(), path.c_str());
            coming->giveUp();
        } else if (coming->state() == Watched::State::READY && sameMaps(coming->maps().inputs, inputs) && sameMaps(coming->maps().outputs, outputs)) {
            const float now = ms();
            if (!returning || now <= 0 || coming->probeMs() * kSlower < now) {
                logInfo("net: %s now on %s", path.c_str(), wayName(way).c_str());
                leaveChip();
                fast = std::move(coming);
                cpu.reset();
                return;
            }
            logInfo("net: %s is still slow (%.1f ms)", wayName(way).c_str(), static_cast<double>(coming->probeMs()));
            rest(way);
            Watched::leave(std::move(coming));
            coming.reset();
            return;
        } else {
            logError("net: %s cannot be used (%s)", wayName(way).c_str(), coming->problem().c_str());
        }
        forbid(way);
        coming.reset();
        callBest();
    }

    /// Asks a chip again that was left because it was slow, now that the phone has been cool for a while.
    void comeBack() {
        if (resting.empty() || coming || relief || returns >= kReturns) return;
        const auto cool = coolSince();
        const auto long_ago = Clock::now() - netTimes().cool;
        if (!cool || *cool > long_ago) return;
        const NetState state(path, host);
        std::vector<Known> all = known;
        for (const Resting& r : resting) if (r.since <= long_ago && !NetHang::now(state.hangFile(r.chip.way))) all.push_back(r.chip);
        const Known* best = bestWay(all);
        if (!best || find(known, best->way)) return;
        known.push_back(*best);
        resting.erase(std::remove_if(resting.begin(), resting.end(), [&](const Resting& r) { return r.chip.way == best->way; }), resting.end());
        ++returns;
        callBest(true);
    }

    void forgetTimes() { times.clear(); passes = 0; }
    Way  way() const { return fast ? fast->way() : cpu_way; }
    float ms() const { return median({times.begin(), times.end()}); }

    /// Hot phones slow down their chips by different amounts.
    void watchTime() {
        if (++passes % kPasses != 0 || !fast || coming || relief) return;
        const Way now = fast->way();
        const float ms = this->ms();
        std::vector<Known> others = known;
        others.erase(std::remove_if(others.begin(), others.end(), [&](const Known& k) { return k.way == now; }), others.end());
        const Known* next = bestWay(others);
        if (!next || ms < kQuick || ms < kSlower * next->ms) return;
        logInfo("net: %s has become slow (%.1f ms)", wayName(now).c_str(), static_cast<double>(ms));
        const Way to = next->way;
        rest(now);
        if (to.chip != Chip::CPU) { callBest(); return; }
        relief = std::make_shared<Relief>();
        relief->way = bestOnCpu();
        std::thread([r = relief, path = path, threads = threads, host = host] {
            std::string problem;
            r->runner = openRunner(path, r->way, threads, host, problem);
            if (!r->runner) logError("net: cannot open %s (%s)", path.c_str(), problem.c_str());
            r->done = true;
        }).detach();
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
    n.comeBack();
    if (!n.fast && !n.cpu && !n.openCpu()) return false;       // there was no memory for it the last time
    if (n.pass()) { n.watchTime(); return true; }
    if (!n.fast) return false;
    logError("net: %s failed, the CPU takes over", wayName(n.fast->way()).c_str());
    // An answer that comes too late is slow, and the heat may be the reason. A wrong one stays wrong.
    if (n.fast->late()) n.rest(n.fast->way()); else n.forbid(n.fast->way());
    n.leaveChip();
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

/// The number behind a name in a list of Linux, for example of /proc/meminfo [MB].
float listed(const char* file, const char* name) {
    std::ifstream list(file);
    std::string word, rest;
    float kb = 0;
    while (list >> word) {
        if (word == name) { list >> kb; break; }
        std::getline(list, rest);
    }
    return kb / 1024;
}

/// Memory in use now: of this process, and of the whole phone (there negative, what is free counts).
struct Memory {
    float own = listed("/proc/self/status", "VmRSS:"), phone = -listed("/proc/meminfo", "MemAvailable:");
};

/// Opens the network on a fast chip, compares its answers and measures its time. False if stopped.
bool tryChip(const std::string& path, Way way, int threads, const NetHost& host, const Runner& cpu, const Pictures& p,
             float seconds, const std::function<bool()>& stop, Known& k) {
    const Memory before;
    // Compiled anew: the time is that of a new phone, and nothing half written by an earlier trial can be read.
    auto chip = std::make_unique<Watched>(path, way, threads, host, p.in[0], Watched::Wish{0, true});
    const auto opened = [&] {
        if (chip->waitOpen(netTimes().prepare + netTimes().others)) return true;
        chip->giveUp();
        k.problem = chip->state() == Watched::State::FAILED ? chip->problem() : "does not come back while it prepares the network";
        return false;
    };
    if (!opened()) return true;
    k.open_ms = chip->openMs();
    k.first_ms = chip->firstMs();
    Maps out = buffers(cpu.outputs);
    const auto compare = [&](int i) {
        if (!chip->run(p.in[i], out, kFirstAnswer)) { k.problem = "does not answer"; return; }
        k.error = std::max(k.error, answerError(cpu, out, p.cpu[i]));
        if (!(k.error <= 1)) k.problem = "gives another answer than the CPU";
    };
    compare(0);
    if (k.problem.empty()) compare(1);
    if (k.problem.empty() && !work(k, seconds, stop, [&](size_t i) { return chip->run(p.in[i % 2], out, kAnswer); })) return false;
    if (k.problem.empty()) compare(0);                 // still right when it is warm?
    if (!k.problem.empty()) return true;
    const Memory now;
    k.own_mb = std::max(0.0f, now.own - before.own);
    k.phone_mb = std::max(0.0f, now.phone - before.phone);
    // Every drive reads what the driver has stored now. Better that it fails here than there.
    chip.reset();
    chip = std::make_unique<Watched>(path, way, threads, host, p.in[0], Watched::Wish{});
    if (opened()) compare(0);
    k.again_ms = chip->openMs();
    if (k.problem.empty()) keepFolder(cacheFolder(host, way, path));
    else if (k.problem != kBusy) k.problem = "from its own store: " + k.problem;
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
    std::vector<Known> now = known;
    if (careful) now.erase(std::remove_if(now.begin(), now.end(), [](const Known& k) { return k.way.chip != Chip::CPU; }), now.end());
    const Known* best = bestWay(now);
    std::vector<NetTrial::Result> all;
    for (const Known& k : known)
        all.push_back({fileName(path), wayName(k.way), k.problem, best && k.way == best->way, k.open_ms, k.first_ms, k.ms, k.error,
                       k.again_ms, k.own_mb, k.phone_mb});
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

void NetTrial::die() {
    NetGuard::withdraw();
    logInfo("net: the trial ends here, a drive needs the phone");
    raise(SIGKILL);                                    // a driver at work would not let the process end by itself
    _exit(1);
}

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
        if (k.problem == kBusy || k.problem == kStuck) continue;   // the next trial finds it free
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
