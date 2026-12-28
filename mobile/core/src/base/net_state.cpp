#include "net_state.hpp"
#include "miles/log.hpp"
#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <mutex>
#include <set>
#include <sstream>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <thread>
#include <unistd.h>

namespace miles {
namespace {

constexpr float kNpuHandicap = 1.25f;          ///< The NPU may be this much slower than the GPU
constexpr float kBytesHandicap = 1.5f;         ///< Boxes shake a little with 8 bits: they must be clearly faster
constexpr char  kCrashMark = 'X', kOnceMark = '1', kWantedMark = 's';
constexpr std::ptrdiff_t kInterruptions = 3;   ///< Closing the app while it prepares a chip is nothing unusual
constexpr size_t kHangs = 2;
constexpr int   kCrashSignals[] = {SIGABRT, SIGSEGV, SIGBUS, SIGILL, SIGFPE};
constexpr size_t kSignals = sizeof(kCrashSignals) / sizeof(kCrashSignals[0]);
constexpr size_t kGuards = 16;

struct Witness {
    char file[512];
    std::atomic<int> thread;                   // 0 = nobody
};
std::atomic<int> guard_files[kGuards];         // file + 1, 0 = free
Witness witnesses[kGuards];
struct sigaction before[kSignals];
std::mutex guards;                             // for guard_count, leaving, before and the free places
int guard_count = 0;
bool leaving = false;                          // this process ends because we want it
std::mutex hangs_lock;
std::set<std::string> hanging;                 // files of the ways whose driver has not come back yet

int threadNumber() { return static_cast<int>(syscall(SYS_gettid)); }

/// Only calls that are allowed in a signal handler. Afterwards the normal crash report follows.
void onCrash(int signal, siginfo_t*, void*) {
    for (auto& s : guard_files) if (const int fd = s.load() - 1; fd >= 0) if (write(fd, &kCrashMark, 1) < 0) break;
    const int here = threadNumber();
    for (const Witness& w : witnesses) if (const int thread = w.thread.load(); thread != 0) {
        const int fd = open(w.file, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
        if (fd < 0 || write(fd, thread == here ? &kCrashMark : &kOnceMark, 1) < 0) break;
        close(fd);
    }
    for (size_t i = 0; i < kSignals; ++i) if (kCrashSignals[i] == signal) sigaction(signal, &before[i], nullptr);
    raise(signal);
}

/// With `guards` held.
void watchSignals() {
    if (guard_count++ > 0) return;
    struct sigaction a {};
    a.sa_sigaction = onCrash;
    a.sa_flags = SA_SIGINFO | SA_ONSTACK;
    for (size_t i = 0; i < kSignals; ++i) sigaction(kCrashSignals[i], &a, &before[i]);
}
void leaveSignals() {
    if (--guard_count == 0) for (size_t i = 0; i < kSignals; ++i) sigaction(kCrashSignals[i], &before[i], nullptr);
}

/// Marks an earlier process left in a file. The caller may hold a lock on it.
std::string marks(int fd) {
    char text[16] = {};
    const ssize_t n = read(fd, text, sizeof(text));
    return std::string(text, static_cast<size_t>(std::max<ssize_t>(n, 0)));
}

/// A link that can be used at any moment, also by another process.
bool link(const std::string& to, const std::string& name) {
    char old[1024];
    const ssize_t n = readlink(name.c_str(), old, sizeof(old));
    if (n > 0 && to == std::string(old, static_cast<size_t>(n))) return true;
    const std::string part = name + "." + std::to_string(getpid());
    unlink(part.c_str());
    if (symlink(to.c_str(), part.c_str()) == 0 && rename(part.c_str(), name.c_str()) == 0) return true;
    unlink(part.c_str());
    return false;
}

/// Removes the last mark. What was in the file before stays.
void unmark(int fd) {
    struct stat s {};
    if (fstat(fd, &s) == 0 && s.st_size > 0 && ftruncate(fd, s.st_size - 1) != 0) logError("net: cannot take back a mark");
}

long long fileSize(const std::string& path) {
    struct stat s {};
    return stat(path.c_str(), &s) == 0 ? static_cast<long long>(s.st_size) : -1;
}

} // namespace

std::string wayName(Way way) { return std::string(chipName(way.chip)) + (way.bytes ? " int8" : ""); }

std::string netFile(const std::string& path, bool bytes) {
    const size_t dot = path.rfind(".tflite");
    return !bytes || dot == std::string::npos ? path : path.substr(0, dot) + ".int8.tflite";
}

std::string readyFile(const std::string& path, bool bytes, const std::string& soc) {
    const std::string name = soc.substr(0, soc.find('-')), file = netFile(path, bytes);
    const size_t end = file.rfind(".tflite");
    return name.empty() || end == std::string::npos ? "" : file.substr(0, end) + "." + name + ".tflite";
}

std::string npuMaker(const std::string& names) {
    std::string text = names;
    for (char& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    std::istringstream words(text);
    for (std::string w; words >> w;) {
        if (w == "qti" || w == "qcom" || w == "qualcomm") return "Qualcomm";
        if (w == "mediatek" || (w.size() > 2 && w.compare(0, 2, "mt") == 0 && std::isdigit(static_cast<unsigned char>(w[2])))) return "MediaTek";
    }
    return {};
}

std::string npuFolder(const NetHost& host, const std::string& maker) {
    const std::string dir = host.state_dir + "/" + maker;
    if (mkdir(dir.c_str(), 0700) != 0 && errno != EEXIST) return {};
    for (const char* part : {"Dispatch", "CompilerPlugin"}) {
        const std::string file = std::string("/libLiteRt") + part + "_" + maker + ".so";
        if (!link(host.library_dir + file, dir + file)) return {};
    }
    return dir;
}

std::string cacheFolder(const NetHost& host, Chip chip) { return host.state_dir + "/cache/" + chipName(chip); }

std::string cacheFolder(const NetHost& host, Way way, const std::string& path) {
    const std::string file = netFile(path, way.bytes);
    return cacheFolder(host, way.chip) + "/" + std::filesystem::path(file).stem().string();
}

bool makeFolder(const std::string& folder) {
    std::error_code e;
    std::filesystem::create_directories(folder, e);
    return access(folder.c_str(), W_OK) == 0;
}

void removeFolder(const std::string& folder) {
    std::error_code e;
    std::filesystem::remove_all(folder, e);
    if (e) logError("net: cannot remove %s", folder.c_str());
}

void keepFolder(const std::string& folder) {
    std::error_code e;
    std::vector<std::string> all{folder};
    for (std::filesystem::recursive_directory_iterator i(folder, e), end; !e && i != end; i.increment(e)) all.push_back(i->path().string());
    for (const std::string& name : all) {
        const int fd = open(name.c_str(), O_RDONLY | O_CLOEXEC);
        if (fd < 0) continue;
        fsync(fd);
        close(fd);
    }
}

std::vector<Way> possibleWays(const std::string& path, const NetHost& host) {
    const bool bytes = fileSize(netFile(path, true)) > 0, chips = !host.library_dir.empty() && !host.state_dir.empty();
    std::vector<Way> ways{{Chip::CPU, false}};
    if (chips) ways.push_back({Chip::NPU, false});
    if (chips) ways.push_back({Chip::GPU, false});
    if (chips && bytes) ways.push_back({Chip::NPU, true});
    if (bytes) ways.push_back({Chip::CPU, true});
    return ways;
}

const Known* find(const std::vector<Known>& known, Way way) {
    for (const Known& k : known) if (k.way == way) return &k;
    return nullptr;
}

bool cpuIsEnough(const std::vector<Known>& known) {
    return std::any_of(known.begin(), known.end(), [](const Known& k) {
        return k.way == Way{} && k.problem.empty() && k.ms > 0 && k.ms <= kMoment;
    });
}

const Known* bestWay(const std::vector<Known>& known) {
    const bool   at_home = cpuIsEnough(known);
    const Known* best = nullptr;
    const auto cost = [](const Known& k) {
        return std::max(k.ms, kQuick) * (k.way.bytes ? kBytesHandicap : 1.0f) / (k.way.chip == Chip::NPU ? kNpuHandicap : 1.0f);
    };
    for (const Known& k : known)
        if (k.problem.empty() && k.ms > 0 && !(at_home && k.way.chip != Chip::CPU) && (!best || cost(k) < cost(*best))) best = &k;
    return best;
}

NetState::NetState(const std::string& path, const NetHost& host) : build_(host.build), ways_(possibleWays(path, host)) {
    if (host.state_dir.empty()) return;
    const size_t slash = path.find_last_of('/');
    stem_ = host.state_dir + "/" + path.substr(slash == std::string::npos ? 0 : slash + 1);
    file_ = stem_ + ".ways";
    for (char& c : build_) if (c == '\n' || c == '\r') c = ' ';
    build_ += " " + std::to_string(fileSize(path)) + " " + std::to_string(fileSize(netFile(path, true)));
}

std::string NetState::wayFile(Way way, const char* ending) const {
    return stem_.empty() ? "" : stem_ + "." + chipName(way.chip) + (way.bytes ? "8" : "") + ending;
}
std::string NetState::guardFile(Way way) const { return wayFile(way, ".trying"); }
std::string NetState::crashFile(Way way) const { return wayFile(way, ".crashed"); }
std::string NetState::hangFile(Way way) const { return wayFile(way, ".hung"); }

std::vector<Known> NetState::load() const {
    std::vector<Known> known;
    if (file_.empty()) return known;
    std::string text;
    if (FILE* f = std::fopen(file_.c_str(), "rb")) {
        char part[1024];
        for (size_t n; (n = std::fread(part, 1, sizeof(part), f)) > 0 && text.size() < 65536;) text.append(part, n);
        std::fclose(f);
    }
    std::istringstream lines(text);
    std::string line;
    if (std::getline(lines, line) && line == build_) {
        while (std::getline(lines, line)) {
            std::istringstream words(line);
            Known k;
            int chip = -1, bytes = -1;
            if (!(words >> chip >> bytes >> k.open_ms >> k.first_ms >> k.ms >> k.error >> k.again_ms >> k.own_mb >> k.phone_mb)) continue;
            k.way = {static_cast<Chip>(chip), bytes == 1};
            if (!std::isfinite(k.ms) || std::find(ways_.begin(), ways_.end(), k.way) == ways_.end()) continue;
            std::getline(words >> std::ws, k.problem);
            known.push_back(k);
        }
    }
    bool changed = false;
    for (const Way& w : ways_) {
        const bool crashed = NetGuard::look(guardFile(w)) == NetGuard::Left::CRASHED || NetWitness::crashed(crashFile(w));
        if (!crashed && !NetHang::often(hangFile(w))) continue;
        Known k;
        k.way = w;
        k.problem = crashed ? "crashed" : "does not answer, twice during a drive";
        logError("net: %s %s, it is not used any more", wayName(w).c_str(), k.problem.c_str());
        known.erase(std::remove_if(known.begin(), known.end(), [&](const Known& o) { return o.way == w; }), known.end());
        known.push_back(k);
        changed = true;
    }
    // Without room for the answer the marks stay: the next process must not trust this way either.
    if (changed && !save(known)) return known;
    for (const Known& k : known) if (!k.problem.empty()) {
        if (NetGuard::look(guardFile(k.way)) != NetGuard::Left::BUSY) unlink(guardFile(k.way).c_str());
        unlink(crashFile(k.way).c_str());
        unlink(hangFile(k.way).c_str());
    }
    return known;
}

bool NetState::save(const std::vector<Known>& known) const {
    if (file_.empty()) return false;
    const std::string part = file_ + "." + std::to_string(getpid());
    FILE* f = std::fopen(part.c_str(), "wb");
    if (!f) { logError("net: cannot write %s", part.c_str()); return false; }
    std::fprintf(f, "%s\n", build_.c_str());
    for (const Known& k : known) {
        std::string problem = k.problem;
        for (char& c : problem) if (c == '\n' || c == '\r') c = ' ';
        std::fprintf(f, "%d %d %.2f %.2f %.3f %.4f %.2f %.1f %.1f %s\n", static_cast<int>(k.way.chip), k.way.bytes ? 1 : 0,
                     static_cast<double>(k.open_ms), static_cast<double>(k.first_ms), static_cast<double>(k.ms),
                     static_cast<double>(k.error), static_cast<double>(k.again_ms), static_cast<double>(k.own_mb),
                     static_cast<double>(k.phone_mb), problem.c_str());
    }
    const bool good = std::fflush(f) == 0 && fsync(fileno(f)) == 0;
    std::fclose(f);
    if (good && std::rename(part.c_str(), file_.c_str()) == 0) return true;
    logError("net: cannot write %s", file_.c_str());
    unlink(part.c_str());
    return false;
}

void NetState::forget() const {
    if (file_.empty()) return;
    unlink(file_.c_str());
    for (const Way& w : ways_) {
        if (NetGuard::look(guardFile(w)) != NetGuard::Left::BUSY) unlink(guardFile(w).c_str());
        unlink(crashFile(w).c_str());
        unlink(hangFile(w).c_str());
    }
}

NetGuard::NetGuard(const std::string& file, std::chrono::milliseconds patience) : file_(file) {
    if (file.empty()) return;
    const auto end = std::chrono::steady_clock::now() + patience;
    for (;;) {
        fd_ = open(file.c_str(), O_RDWR | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
        if (fd_ < 0) return;
        // The one before removes the file when it is done: then this lock is on a file that nobody finds any more.
        struct stat mine {}, now {};
        if (flock(fd_, LOCK_EX | LOCK_NB) == 0 && fstat(fd_, &mine) == 0 && stat(file.c_str(), &now) == 0 && mine.st_ino == now.st_ino) {
            interrupted_ = mine.st_size > 0;
            break;
        }
        close(fd_);
        fd_ = -1;
        if (std::chrono::steady_clock::now() >= end) { busy_ = true; return; }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    const std::lock_guard<std::mutex> hold(guards);
    if (write(fd_, leaving ? &kWantedMark : &kOnceMark, 1) != 1 || fsync(fd_) != 0) logError("net: cannot write %s", file.c_str());
    for (auto& s : guard_files) { int none = 0; if (s.compare_exchange_strong(none, fd_ + 1)) break; }
    watchSignals();
}

NetGuard::~NetGuard() {
    if (fd_ < 0) return;
    {
        const std::lock_guard<std::mutex> hold(guards);
        for (auto& s : guard_files) { int mine = fd_ + 1; s.compare_exchange_strong(mine, 0); }
        leaveSignals();
    }
    unlink(file_.c_str());
    close(fd_);
}

void NetGuard::withdraw() {
    const std::lock_guard<std::mutex> hold(guards);
    if (leaving) return;
    leaving = true;
    for (auto& s : guard_files) if (const int fd = s.exchange(0) - 1; fd >= 0) {
        unmark(fd);
        // The note stays: what the driver has written so far is only half of it.
        if (struct stat rest {}; fstat(fd, &rest) == 0 && rest.st_size == 0 && write(fd, &kWantedMark, 1) != 1) break;
    }
}

NetGuard::Left NetGuard::look(const std::string& file) {
    const int fd = file.empty() ? -1 : open(file.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return Left::NOTHING;
    Left left = Left::BUSY;
    if (flock(fd, LOCK_EX | LOCK_NB) == 0) {               // a dead process holds no lock
        const std::string text = marks(fd);
        const bool crashed = text.find(kCrashMark) != std::string::npos || std::count(text.begin(), text.end(), kOnceMark) >= kInterruptions;
        left = crashed ? Left::CRASHED : Left::INTERRUPTED;
    }
    close(fd);
    return left;
}

void NetHang::note(const std::string& file) {
    if (file.empty()) return;
    const std::lock_guard<std::mutex> hold(hangs_lock);
    if (!hanging.insert(file).second) return;
    const int fd = open(file.c_str(), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600);
    if (fd < 0 || write(fd, &kOnceMark, 1) != 1) logError("net: cannot write %s", file.c_str());
    if (fd >= 0) close(fd);
}

void NetHang::isBack(const std::string& file, bool only_slow) {
    const std::lock_guard<std::mutex> hold(hangs_lock);
    if (hanging.erase(file) == 0 || !only_slow) return;
    const int fd = open(file.c_str(), O_WRONLY | O_CLOEXEC);
    if (fd < 0) return;                                    // forgotten in the meantime
    unmark(fd);
    close(fd);
}

bool NetHang::now(const std::string& file) {
    const std::lock_guard<std::mutex> hold(hangs_lock);
    return hanging.count(file) > 0;
}

bool NetHang::often(const std::string& file) {
    const int fd = file.empty() ? -1 : open(file.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    const std::string text = marks(fd);
    close(fd);
    return text.size() >= kHangs;
}

NetWitness::NetWitness(const std::string& file) : file_(file) {
    if (file.empty() || file.size() >= sizeof(Witness::file)) return;
    const std::lock_guard<std::mutex> hold(guards);
    for (size_t i = 0; i < kGuards && place_ < 0; ++i) if (witnesses[i].thread == 0) place_ = static_cast<int>(i);
    if (place_ < 0) return;
    Witness& w = witnesses[place_];
    std::memcpy(w.file, file.c_str(), file.size() + 1);
    w.thread = threadNumber();
    watchSignals();
}

NetWitness::~NetWitness() {
    if (place_ < 0) return;
    const std::lock_guard<std::mutex> hold(guards);
    witnesses[place_].thread = 0;
    leaveSignals();
    unlink(file_.c_str());                                 // a good end: what happened once before is forgiven
}

bool NetWitness::crashed(const std::string& file) {
    const int fd = file.empty() ? -1 : open(file.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    const std::string text = marks(fd);
    close(fd);
    return text.find(kCrashMark) != std::string::npos || text.size() >= 2;
}

} // namespace miles
