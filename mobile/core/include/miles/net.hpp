#ifndef MILES_NET_HPP
#define MILES_NET_HPP

/**
 * @file net.hpp
 * @brief Runs neural networks (.tflite) on the NPU, the GPU or the CPU of the phone.
 *
 * A network never depends on a fast chip: each phone starts on the CPU, tries the others once in the
 * background (NetTrial) and remembers the fastest one that gives the right answer. A chip that fails
 * during the drive is left within a second; one that crashed or did not come back twice is not used any more.
 */

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace miles {

enum class Chip : uint8_t { CPU, GPU, NPU };

/// What the networks need to know about the phone. Without it they run on the CPU and remember nothing.
struct NetHost {
    std::string library_dir;       ///< Folder with the native libraries of the app
    std::string state_dir;         ///< Writable folder: choices and compiled networks
    std::string build;             ///< App version and Android build. Another text: everything is tried again
};
void setNetHost(const NetHost& host);

/// Tell it about once per second during a drive: true = the phone has room for more work. A chip that was left because it
/// had become slow gets another chance when this was true for some minutes, at most a few times. Never told: it stays away.
void setPhoneCool(bool cool);

/// Networks that open from now on stay on the CPU, and the results name the fastest way there. For the rest of a drive
/// in which the app crashed: a second crash within two minutes would be the end of it.
void setNetsCareful(bool careful);

/// One input or output: numbers of one place in the picture stand together (row, column, channel).
struct NetMap {
    std::string name;
    int rows = 0, columns = 0, channels = 0;
    size_t size() const { return static_cast<size_t>(rows) * static_cast<size_t>(columns) * static_cast<size_t>(channels); }
};

/// One network. Not thread-safe: use one instance per thread.
class Net {
public:
    Net();
    ~Net();
    Net(Net&&) noexcept;
    Net& operator=(Net&&) noexcept;

    /// `path` is the file with float weights, "x.tflite"; "x.int8.tflite" beside it is used where it is faster.
    /// Opens it on the remembered chip, else on the CPU. Returns false and logs on error.
    /// `highest` = GPU keeps it away from the NPU, = CPU from both, however fast they are.
    bool open(const std::string& path, int threads, Chip highest = Chip::NPU);
    bool loaded() const;

    const std::vector<NetMap>& inputs() const;
    const std::vector<NetMap>& outputs() const;
    /// Position of a map by its name, or -1.
    int input(const std::string& name) const;
    int output(const std::string& name) const;

    float* in(int i);              ///< Fill before run(); stays valid until the next open()
    const float* out(int i) const; ///< Valid after a successful run()

    /// One pass. On an error or a hanging chip it repeats the work on the CPU, so it is false only if that fails too.
    bool run();

    Chip  chip() const;            ///< Where the last pass ran
    /// True while the CPU only stands in for the fast chip of this phone, which is not ready yet or has failed.
    /// Moves to the chip as soon as it is ready, also without a pass on the CPU.
    bool  waits();
    float milliseconds() const;    ///< Typical time of one pass on this chip, 0 before the first one

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

/// What an open network does at the moment.
struct NetStatus {
    std::string net;               ///< File name
    std::string way;               ///< "NPU", "GPU", "CPU int8", ...
    float ms = 0;                  ///< Typical time of one pass
    float per_second = 0;          ///< Passes per second, 0 = resting
};
/// All open networks. May be called from any thread.
std::vector<NetStatus> netStatus();

/// How often a network is needed during a drive.
struct NetLoad {
    std::string path;
    float per_second = 0;
    Chip highest = Chip::NPU;
};

/// Tries the chips once per phone and reports about them.
/// Run it on a background thread, best in a process of its own: a broken driver may end the process.
class NetTrial {
public:
    /// One way of running a network and how it went.
    struct Result {
        std::string net;           ///< File name
        std::string way;           ///< "NPU int8", "GPU", "CPU int8", ...
        std::string problem;       ///< Why it is not used; empty = right and usable
        bool  chosen  = false;
        float open_ms = 0;         ///< Loading, with compilation if that was necessary
        float first_ms = 0;        ///< First pass
        float ms = 0;              ///< Median of the last passes, after some seconds of work
        float error = 0;           ///< Difference to the CPU, 1 = largest one accepted
        float again_ms = 0;        ///< Loading once more, now that the chip has its compiled network. 0 = not done
        float own_mb = 0;          ///< Memory of this process that the network took
        float phone_mb = 0;        ///< The same for the whole phone, with that of the drivers. Other apps disturb it
    };
    /// True if a network was not yet tried on this phone.
    static bool needed(const std::string& path);
    /// What is known about this network so far; tries nothing.
    static std::vector<Result> results(const std::string& path);
    /// Forgets all results, also crashes.
    static void forget(const std::string& path);
    /// Tries what is unknown. `seconds` of work per way; `all`: also ways that the choice does not need.
    /// `stop` is asked between two passes. If the process dies, call it again: it goes on after the way that failed.
    /// To end it at once, also while a driver prepares a network: die().
    static std::vector<Result> run(const std::string& path, int threads, float seconds, bool all,
                                   const std::function<bool()>& stop = {});
    /// All networks at the same time, each on its chosen chip and in a thread of its own, as during a drive. Networks that
    /// do not open are left out. Those that must stay on the CPU get one thread there, the others `threads`.
    /// Gives the times under this load and how many passes per second were reached.
    static std::vector<NetStatus> together(const std::vector<NetLoad>& loads, int threads, float seconds,
                                           const std::function<bool()>& stop = {});
    /// Ends this process at once and notes that this was no crash. A trial in it goes on with the same chip next time.
    [[noreturn]] static void die();
    /// What the drivers say about themselves and which of their libraries can be loaded: lines for the report. Loads drivers.
    static std::vector<std::string> drivers();
};

const char* chipName(Chip chip);

} // namespace miles

#endif
