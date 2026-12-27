#ifndef MILES_SOURCE_HPP
#define MILES_SOURCE_HPP

#include "miles/types.hpp"

namespace miles {

/// Something that can be shown: the live drive, a recorded trip or the demo.
/// stateAt() may be called from any thread.
class StateSource {
public:
    virtual ~StateSource() = default;
    /// State at time `t` of this source's own clock. False if there is nothing to show.
    virtual bool stateAt(Time t, LiveState& out) = 0;
};

} // namespace miles

#endif
