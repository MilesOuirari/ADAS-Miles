#ifndef MILES_BASE_NET_RUNNER_HPP
#define MILES_BASE_NET_RUNNER_HPP

#include "miles/net.hpp"
#include <chrono>

namespace miles {

/// How long the networks have patience. Only tests change it, before they open a network.
struct NetTimes {
    using Ms = std::chrono::milliseconds;
    Ms prepare{120000};            ///< A driver that needs longer to prepare a network does not come back
    Ms others{60000};              ///< Another process may still be preparing the same network
    Ms cool{180000};               ///< So long has the phone to be cool before a chip that became slow is asked again
};
NetTimes& netTimes();

/// A chip together with one of the two files of a network.
struct Way {
    Chip chip  = Chip::CPU;
    bool bytes = false;            ///< The file with 8-bit numbers

    bool operator==(const Way& o) const { return chip == o.chip && bytes == o.bytes; }
};
std::string wayName(Way way);

/// "x.tflite" or, for bytes, "x.int8.tflite".
std::string netFile(const std::string& path, bool bytes);
/// The same network compiled ahead for one chip: "x.SM8750.tflite", "x.int8.SM8750.tflite".
/// `soc` is the name Android gives the chip; what follows a hyphen does not count. Empty without a name.
std::string readyFile(const std::string& path, bool bytes, const std::string& soc);

/// Who made the NPU: "Qualcomm", "MediaTek" or, if the app has no library for it, nothing. From the names Android gives the chip.
std::string npuMaker(const std::string& names);
/// A folder that shows only the NPU libraries of this maker: LiteRT takes the first one it finds in a folder,
/// and on the phone of the other maker that one never starts. Empty if the state folder cannot be written.
std::string npuFolder(const NetHost& host, const std::string& maker);

/// Where the drivers of a chip keep what they compiled: one folder per network in it, named like the file without its ending.
std::string cacheFolder(const NetHost& host, Chip chip);
std::string cacheFolder(const NetHost& host, Way way, const std::string& path);
bool makeFolder(const std::string& folder);    ///< False if nothing can be written there

/// A network that is open on one chip. Buffers are those of `Net`: float, channels last.
class Runner {
public:
    virtual ~Runner() = default;
    virtual bool run(const std::vector<std::vector<float>>& in, std::vector<std::vector<float>>& out) = 0;

    std::vector<NetMap> inputs, outputs;
    /// Size of one step of each output, 0 for float files.
    std::vector<float> steps;
};

/// Opens a network. Null and a reason in `problem` if this phone can not do it.
using OpenRunner = std::function<std::unique_ptr<Runner>(const std::string& path, Way way, int threads,
                                                         const NetHost& host, std::string& problem)>;

/// With LiteRT, or what a test put in its place.
std::unique_ptr<Runner> openRunner(const std::string& path, Way way, int threads, const NetHost& host, std::string& problem);
void replaceRunner(OpenRunner open);           ///< For tests; an empty function restores LiteRT

std::unique_ptr<Runner> openLiteRt(const std::string& path, Way way, int threads, const NetHost& host, std::string& problem);

NetHost netHost();

/// What Android calls the maker of the chip, the chip and the board; empty elsewhere.
struct ChipNames { std::string maker, model, hardware, platform; };
ChipNames chipNames();
std::string npuMaker(const ChipNames& names);

/// A function of a library that is already loaded, null if it has none of this name.
void* loadedFunction(const char* library, const char* name);
std::vector<std::string> describeDrivers(const NetHost& host, const ChipNames& names);

} // namespace miles

#endif
