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
    /// False if the patches contradict each other.
    bool add(const std::vector<GroundShift>& shifts, const CameraPose& pose, const Estimate& now);
    bool belief(Belief& out) const;

private:
    Belief sum_;
    int    pairs_ = 0;
};

} // namespace calib
} // namespace miles

#endif
