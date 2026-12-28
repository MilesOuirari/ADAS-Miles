#ifndef MILES_BASE_NET_WATCHED_HPP
#define MILES_BASE_NET_WATCHED_HPP

#include "net_state.hpp"
#include <chrono>

namespace miles {

/// The reason if somebody else is preparing the same network. It says nothing about the chip.
inline constexpr const char* kBusy = "in use by another process";
/// The same if the driver still hangs in another network.
inline constexpr const char* kStuck = "another network does not come back from this chip";

/**
 * A network on the GPU or the NPU, on a thread of its own. Drivers may hang or take seconds to prepare: the
 * caller never waits longer than it wants. A thread that hangs is left alone, with a mark of `NetHang` until it comes back.
 */
class Watched {
public:
    using Wait = std::chrono::milliseconds;
    enum class State : uint8_t { OPENING, READY, FAILED };

    struct Wish {
        int  probes = 0;                       ///< More passes, to see how quick the chip is now
        bool fresh = false;                    ///< Forget what the driver compiled before
    };

    /// Opens the network and does one pass with `sample`, both under the protection of a `NetGuard`.
    Watched(const std::string& path, Way way, int threads, const NetHost& host, std::vector<std::vector<float>> sample, Wish wish);
    /// Waits a moment until the driver has given back what it took.
    ~Watched();
    /// The same without waiting, for somebody who has the next picture to look at.
    static void leave(std::unique_ptr<Watched> chip);

    State state() const;
    bool waitOpen(Wait limit) const;           ///< False: still opening, or failed
    bool overdue() const;                      ///< The driver has had enough time to prepare the network
    void giveUp();
    bool late() const;                         ///< It did not answer in time. Perhaps it was only slow, see `NetHang`
    std::string problem() const;
    float openMs() const;
    float firstMs() const;
    float probeMs() const;                     ///< Median of the probes
    Way way() const { return way_; }
    const Runner& maps() const;                ///< Sizes, once it is READY

    bool run(const std::vector<std::vector<float>>& in, std::vector<std::vector<float>>& out, Wait limit);

private:
    struct Shared;
    void quit(bool wait);
    std::shared_ptr<Shared> shared_;
    Way way_;
};

float median(std::vector<float> v);            ///< 0 without any

/// Compares an answer with that of the CPU for the same file. 1 = largest accepted difference.
float answerError(const Runner& maps, const std::vector<std::vector<float>>& answer, const std::vector<std::vector<float>>& cpu);

/// A drawn street with a car for every input: in colour for three channels, its brightness in all channels otherwise.
/// Values 0..255. `kind` 0 or 1.
std::vector<std::vector<float>> testPicture(const std::vector<NetMap>& inputs, int kind);

} // namespace miles

#endif
