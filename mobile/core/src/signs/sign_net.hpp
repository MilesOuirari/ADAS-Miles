#ifndef MILES_SIGNS_SIGN_NET_HPP
#define MILES_SIGNS_SIGN_NET_HPP

#include "view.hpp"
#include <array>
#include <memory>

namespace miles {

/// What the network can say about a sign. The first classes are the limits.
constexpr std::array<int, 14> kLimits{5, 10, 20, 30, 40, 50, 60, 70, 80, 90, 100, 110, 120, 130};
constexpr size_t kEndClass = kLimits.size(), kTownClass = kEndClass + 1, kTownEndClass = kTownClass + 1;
constexpr size_t kOtherClass = kTownEndClass + 1, kSignClasses = kOtherClass + 1;

/// The limit behind a sign of this class [km/h], -1 = general rules apply again.
constexpr int limitOf(size_t sign_class) {
    if (sign_class == kTownClass) return 50;
    return sign_class < kLimits.size() ? kLimits[sign_class] : -1;
}

/// What hangs below it. OTHERS: only for lorries, a side road and the like. TIME: only at certain
/// hours. INFO: a reason or a length, the limit is meant for us.
enum Plate : size_t { PLATE_NONE, PLATE_WET, PLATE_OTHERS, PLATE_TIME, PLATE_INFO, PLATE_COUNT };

struct Reading {
    std::array<float, kSignClasses> sign{};      ///< Probabilities, sum 1
    std::array<float, PLATE_COUNT>  plate{};
};

/// Runs three networks: "signs.tflite" finds round signs and the yellow town signs, "signs_read.tflite" and
/// "signs_board.tflite" beside it read them.
class SignNet {
public:
    SignNet();
    ~SignNet();

    /// `path` of the first one.
    bool load(const std::string& path, int threads);
    bool loaded() const;

    /// Searches `rows` picture rows from `first_row` on; round signs first, then boards, the strongest first.
    void find(const Image& image, int first_row, int rows, std::vector<Disc>& found);
    /// Reads the signs and moves the discs to where the signs exactly are. Boards have no plates.
    void read(const Image& image, std::vector<Disc>& discs, std::vector<Reading>& readings);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace miles

#endif
