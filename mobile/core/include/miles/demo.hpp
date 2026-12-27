#ifndef MILES_DEMO_HPP
#define MILES_DEMO_HPP

#include "miles/source.hpp"
#include <memory>

namespace miles {

/// A drive that runs without camera, taken from the simulator's traffic. For
/// trying the app at home. LiveState::demo is always true. Runs on for ever.
class DemoDrive : public StateSource {
public:
    explicit DemoDrive(uint32_t seed = 1);
    ~DemoDrive() override;
    bool stateAt(Time t, LiveState& out) override;   ///< t = seconds since start, must not go back

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace miles

#endif
