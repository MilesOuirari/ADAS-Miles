#ifndef MILES_BASE_NET_STATE_HPP
#define MILES_BASE_NET_STATE_HPP

#include "net_runner.hpp"
#include <chrono>
#include <vector>

namespace miles {

/// What this phone knows about one way of running a network.
struct Known {
    Way   way;
    float open_ms = 0, first_ms = 0, ms = 0, error = 0;
    std::string problem;           ///< Empty = usable
    float again_ms = 0, own_mb = 0, phone_mb = 0;                  ///< As in NetTrial::Result
};

/// Ways that make sense for these files, in the order of the trial: the CPU gives the answers for the others.
std::vector<Way> possibleWays(const std::string& path, const NetHost& host);

const Known* find(const std::vector<Known>& known, Way way);

/// [ms] Being faster than this brings nothing: pictures come every 33 ms.
constexpr float kQuick = 8.0f;
/// What the CPU does in this time stays there: every other chip costs memory and time for starting. [ms]
constexpr float kMoment = 3.0f;

/// The fastest usable way, null if nothing is known. The NPU wins a close race, because the display needs the GPU,
/// and so does the float file, because it is more exact.
const Known* bestWay(const std::vector<Known>& known);
bool cpuIsEnough(const std::vector<Known>& known);

/// Memory between two starts: one small text file per network in the state folder. A new app version, another
/// Android or a changed network makes it void.
class NetState {
public:
    NetState(const std::string& path, const NetHost& host);

    /// Takes over crashes and drivers that did not come back since the last call.
    std::vector<Known> load() const;
    bool save(const std::vector<Known>& known) const;      ///< False if there is no room for it
    void forget() const;
    std::string guardFile(Way way) const;
    std::string crashFile(Way way) const;
    std::string hangFile(Way way) const;

private:
    std::string wayFile(Way way, const char* ending) const;
    std::string file_, build_, stem_;
    std::vector<Way> ways_;
};

/**
 * Stands while a driver does something for the first time. If the process dies meanwhile, the file stays
 * and tells the next start what happened: a crash forbids the way at once; an end from outside (app closed,
 * battery empty) is forgiven twice, one that we wanted (withdraw()) always.
 */
class NetGuard {
public:
    /// Waits up to `patience` for another process, or an earlier drive, that is at it.
    explicit NetGuard(const std::string& file, std::chrono::milliseconds patience = {});
    ~NetGuard();
    NetGuard(const NetGuard&) = delete;
    NetGuard& operator=(const NetGuard&) = delete;
    bool standing() const { return fd_ >= 0; }
    bool busy() const { return busy_; }        ///< Somebody else is still at it
    bool interrupted() const { return interrupted_; }          ///< The one before did not come to an end
    /// This process is about to end because we want it. No guard stands any more, also none that comes now.
    static void withdraw();

    enum class Left : uint8_t { NOTHING, BUSY, INTERRUPTED, CRASHED };
    /// What an earlier process left there.
    static Left look(const std::string& file);

private:
    std::string file_;
    int fd_ = -1;
    bool busy_ = false, interrupted_ = false;
};

/**
 * A chip that does not answer in time. Its mark stays if the driver never comes back; with the second mark the way is
 * given up. A chip that answers a little late was only slow: then the mark goes away again.
 */
class NetHang {
public:
    static void note(const std::string& file);
    static void isBack(const std::string& file, bool only_slow);
    static bool now(const std::string& file);                  ///< A thread of this process is still waiting for it
    static bool often(const std::string& file);
};

/**
 * Stands on the thread of a chip as long as it works. A crash of the process leaves a file: one on this thread
 * forbids the way at once, one on any other thread if it happens twice without a good end in between. Nothing is
 * written as long as all goes well, and an end from outside does not count.
 */
class NetWitness {
public:
    explicit NetWitness(const std::string& file);
    ~NetWitness();
    NetWitness(const NetWitness&) = delete;
    NetWitness& operator=(const NetWitness&) = delete;

    static bool crashed(const std::string& file);

private:
    std::string file_;
    int place_ = -1;
};

void removeFolder(const std::string& folder);
/// Everything in it survives an empty battery.
void keepFolder(const std::string& folder);

} // namespace miles

#endif
