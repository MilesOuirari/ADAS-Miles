#ifndef MILES_BASE_NET_WATCHED_HPP
#define MILES_BASE_NET_WATCHED_HPP

#include "net_state.hpp"
#include <chrono>

namespace miles {

/// The reason if somebody else is preparing the same network. It says nothing about the chip.
inline constexpr const char* kBusy = "in use by another process";

/**
 * A network on the GPU or the NPU, on a thread of its own. Drivers may hang or take seconds to prepare: the
 * caller never waits longer than it wants. A thread that hangs is left alone.
 */
class Watched {
public:
    using Wait = std::chrono::milliseconds;
    enum class State : uint8_t { OPENING, READY, FAILED };

    /// Opens the network and does one pass with `sample`, both under the protection of a `NetGuard`.
    Watched(const std::string& path, Way way, int threads, const NetHost& host, std::vector<std::vector<float>> sample);
    ~Watched();

    State state() const;
    bool waitOpen(Wait limit) const;           ///< False: still opening, or failed
    std::string problem() const;
    float openMs() const;
    float firstMs() const;
    Way way() const { return way_; }
    const Runner& maps() const;                ///< Sizes, once it is READY

    bool run(const std::vector<std::vector<float>>& in, std::vector<std::vector<float>>& out, Wait limit);

private:
    struct Shared;
    std::shared_ptr<Shared> shared_;
    Way way_;
};

/// Compares an answer with that of the CPU for the same file. 1 = largest accepted difference.
float answerError(const Runner& maps, const std::vector<std::vector<float>>& answer, const std::vector<std::vector<float>>& cpu);

/// A drawn street with a car for every input: in colour for three channels, its brightness in all channels otherwise.
/// Values 0..255. `kind` 0 or 1.
std::vector<std::vector<float>> testPicture(const std::vector<NetMap>& inputs, int kind);

} // namespace miles

#endif
