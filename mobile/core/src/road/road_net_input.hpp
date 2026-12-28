#ifndef MILES_ROAD_NET_INPUT_HPP
#define MILES_ROAD_NET_INPUT_HPP

#include "miles/types.hpp"
#include <deque>
#include <vector>

namespace miles {
namespace road_net {

/// What the network looks at: two views of 512 x 256 pixels by a camera that looks exactly along the driving direction.
struct View { float focal, cx, cy; };
constexpr View kNear{910.0f, 256.0f, 47.6f};          ///< 31 degrees wide
constexpr View kWide{455.0f, 256.0f, 151.8f};         ///< 59 degrees wide
constexpr int  kRows = 128, kColumns = 256;           ///< Cells of 2 x 2 pixels
constexpr int  kPlanes = 6;                           ///< Four gray values of a cell, U, V
constexpr size_t kCells = static_cast<size_t>(kRows) * kColumns;

/// One picture as both views see it: cell by cell, kPlanes values each.
struct Seen {
    Time t = 0;
    std::vector<uint8_t> near, wide;
};

/// False if the picture description makes no sense.
bool look(const Picture& picture, const CameraPose& pose, Seen& out);

/// Remembers pictures for as long as they may be needed.
class Memory {
public:
    void clear() { seen_.clear(); }
    /// Takes the picture and returns the one that is 0.2 s older, null if there is none.
    const Seen* add(Seen&& now);
    const Seen& newest() const { return seen_.back(); }
private:
    std::deque<Seen> seen_;
};

/// Older and newer picture side by side, as the network wants them: 2 * kPlanes values per cell.
void fill(const std::vector<uint8_t>& older, const std::vector<uint8_t>& newer, float* input);

} // namespace road_net
} // namespace miles

#endif
