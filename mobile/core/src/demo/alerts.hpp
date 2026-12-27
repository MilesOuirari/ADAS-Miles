#ifndef MILES_DEMO_ALERTS_HPP
#define MILES_DEMO_ALERTS_HPP

#include "miles/types.hpp"

namespace miles::demo {

/// Warnings for the demo: when a driver would have to brake firmly for somebody
/// ahead. Same limits as on a real drive; the simulated driver does nothing else wrong.
class Alerts {
public:
    void update(LiveState& state, float dt);

private:
    Alert shown_;
    float calm_ = 0;       ///< Without a reason [s]
    float firm_ = 0;       ///< How long braking has been needed [s]
    float hard_ = 0;
};

} // namespace miles::demo

#endif
