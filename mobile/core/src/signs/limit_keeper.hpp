#ifndef MILES_SIGNS_LIMIT_KEEPER_HPP
#define MILES_SIGNS_LIMIT_KEEPER_HPP

#include "sign_track.hpp"
#include <deque>

namespace miles {

/// Decides which limit applies from the signs that were passed and the way driven since.
class LimitKeeper {
public:
    void reset();

    /// Call with every picture, `passed` may be empty.
    SpeedLimit update(const Spot& car, const std::vector<PassedSign>& passed);

private:
    void settle(const Spot& car);           ///< Signs of one place are decided together
    void accept(const PassedSign& sign);
    bool turned(float angle, double begin) const;       ///< Since the driven distance `begin`

    struct Bend { double driven; float heading; };
    SpeedLimit              limit_;
    double                  since_ = 0;     ///< Driven distance at the last sign that counts
    double                  likely_ = 0;    ///< ... and where the speed last fitted its limit
    bool                    behind_bend_ = false;       ///< The road has turned far since that sign
    std::vector<PassedSign> waiting_;
    std::deque<Bend>        way_;           ///< Headings over the last metres
};

} // namespace miles

#endif
