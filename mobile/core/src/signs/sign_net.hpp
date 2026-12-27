#ifndef MILES_SIGNS_SIGN_NET_HPP
#define MILES_SIGNS_SIGN_NET_HPP

#include "view.hpp"
#include <array>
#include <memory>

namespace miles {

/// What the network can say about a round sign. The first classes are the limits.
constexpr std::array<int, 14> kLimits{5, 10, 20, 30, 40, 50, 60, 70, 80, 90, 100, 110, 120, 130};
constexpr size_t kEndClass = kLimits.size(), kOtherClass = kEndClass + 1, kSignClasses = kOtherClass + 1;

/// What hangs below it. OTHERS: only for lorries, a side road and the like. TIME: only at certain
/// hours. INFO: a reason or a length, the limit is meant for us.
enum Plate : size_t { PLATE_NONE, PLATE_WET, PLATE_OTHERS, PLATE_TIME, PLATE_INFO, PLATE_COUNT };

struct Reading {
    std::array<float, kSignClasses> sign{};      ///< Probabilities, sum 1
    std::array<float, PLATE_COUNT>  plate{};
};

/// Runs the two networks in signs.onnx: one finds round signs, one reads them.
class SignNet {
public:
    SignNet();
    ~SignNet();

    bool load(const std::string& path, int threads);
    bool loaded() const;

    /// Searches `rows` picture rows from `first_row` on; strongest first.
    void find(const Image& image, int first_row, int rows, std::vector<Disc>& found);
    /// Reads the signs and moves the discs to where the signs exactly are.
    void read(const Image& image, std::vector<Disc>& discs, std::vector<Reading>& readings);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace miles

#endif
