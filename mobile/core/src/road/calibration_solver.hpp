#ifndef MILES_ROAD_CALIBRATION_SOLVER_HPP
#define MILES_ROAD_CALIBRATION_SOLVER_HPP

#include "calibration_ground.hpp"
#include <vector>

namespace miles {
namespace calib {

/// The four unknowns; SIZE is the logarithm of the camera height.
enum : int { PITCH, YAW, ROLL, SIZE, UNKNOWNS };

/// What one observation says about the unknowns, as normal equations: info * x = value.
struct Belief {
    double info[UNKNOWNS][UNKNOWNS] = {};
    double value[UNKNOWNS] = {};

    void add(int k, double mean, double sigma);
    void add(const Belief& other, double weight = 1);
    bool empty() const;
    /// The unknown `k` alone, the others free; false if nothing is known.
    bool single(int k, double& mean, double& sigma) const;
};

struct Estimate {
    double mean[UNKNOWNS] = {}, sigma[UNKNOWNS] = {};
    double spread = 1;                ///< Disagreement of the observations, 1 = as expected
};

/// Joins observations; those far from the others count less.
Estimate combine(const Belief& start, const std::vector<Belief>& beliefs);

/// Collects the shifts of road patches over about one second.
class GroundSum {
public:
    /// `pose` is the one the shifts were measured with, `now` the present knowledge.
    /// False if the patches contradict each other or are still too few.
    bool add(const std::vector<GroundShift>& shifts, const CameraPose& pose, const Estimate& now);
    bool belief(Belief& out) const;
    /// Pairs of pictures that agree with each other.
    int  pairs() const { return pairs_ + (agreed_ ? static_cast<int>(few_.size()) : 0); }
    /// Begins the next second. Patches that were too few go on waiting for others.
    void next();

private:
    /// Two pictures and the patches found in both.
    struct Pair {
        double at[UNKNOWNS];                  ///< Pose they were measured with
        std::vector<GroundShift> shifts;
    };
    static bool fit(std::vector<Pair>& pairs, const Estimate& now, bool search, Belief& out);
    bool gather(Pair& pair, const Estimate& now);
    void settle();

    Belief sum_;
    int    pairs_ = 0;                        ///< In `sum_`
    std::vector<Pair> few_;                   ///< With too few patches to be judged alone
    Belief together_;                         ///< What they say together
    bool   agreed_ = false;                   ///< They say something
};

} // namespace calib
} // namespace miles

#endif
