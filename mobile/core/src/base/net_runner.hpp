#ifndef MILES_BASE_NET_RUNNER_HPP
#define MILES_BASE_NET_RUNNER_HPP

#include "miles/net.hpp"

namespace miles {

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

} // namespace miles

#endif
