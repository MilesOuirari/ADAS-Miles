#ifndef MILES_WARNINGS_HPP
#define MILES_WARNINGS_HPP

#include "miles/types.hpp"
#include <memory>

namespace miles {

struct WarningSettings {
    float closing_sensitivity = 1.0f;   ///< 0.7 = later, 1 = normal, 1.3 = earlier
    float speeding_margin     = 1.4f;   ///< Above the limit before a warning [m/s]
    bool  closing_in = true, too_close = true, person = true;
    bool  speeding = true, lane_drift = false, lead_moved = true;
};

/**
 * Decides when to warn. Rules: only `reliable` tracks and a valid camera pose
 * may cause CLOSING_IN, TOO_CLOSE or PERSON_AHEAD, where `ttc_reliable` is enough
 * for CLOSING_IN and PERSON_AHEAD; never from a single picture; a `refuted` track
 * causes no CLOSING_IN;
 * an alert ends with hysteresis and does not repeat for the same cause within
 * a few seconds, unless hard braking is needed once more; the driver braking
 * already lowers urgency.
 */
class Warner {
public:
    Warner();
    ~Warner();
    void  configure(const WarningSettings& s, float own_width = 1.84f);     ///< Width of the own car [m]
    void  reset();
    /// Fills state.alert from the other members of `state`.
    void  update(LiveState& state);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace miles

#endif
