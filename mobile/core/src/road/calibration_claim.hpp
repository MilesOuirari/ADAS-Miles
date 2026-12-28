#ifndef MILES_ROAD_CALIBRATION_CLAIM_HPP
#define MILES_ROAD_CALIBRATION_CLAIM_HPP

#include "calibration_ground.hpp"
#include "calibration_solver.hpp"
#include <vector>

namespace miles {
namespace calib {

/**
 * A position of the phone that is probably still right, because it was right in the last drive or before
 * somebody took the phone out. The first seconds of driving tell whether it is. Until then nobody may rely on it,
 * and the calibration goes on as if there was none, so a wrong claim costs hardly any time.
 *
 * Two witnesses are asked. The texture of the road moves as expected only if angles and height are right; on a wet
 * road or at night there is little of it. The vanishing point of the lane borders knows pitch and yaw, but not on
 * hilltops and while the car changes the lane; of the height it only knows whether the lane is as wide as lanes are.
 * One of them is enough if it is sure. The height may be wrong although the angles are right, in another car for
 * example: then only the angles are confirmed. If both deny the angles, the phone may sit in the same holder and look
 * elsewhere: then the claim is aimed again and has to be confirmed like that.
 */
class Claim {
public:
    void open(const CameraPose& pose);
    void close() { open_ = false; }
    bool isOpen() const { return open_; }
    const CameraPose& pose() const { return pose_; }

    /// Forgets what was seen; the phone may have been touched.
    void restart();
    /// The motion sensors have measured a turn of the phone [rad]: the claim turns with it.
    void turn(double pitch, double yaw, double roll);

    /// Direction of the road from a vanishing point, in the axes of the car [rad].
    void sees(double pitch, double yaw);
    /// Width of the own lane [m], measured with the claim.
    void seesLane(float lane_width, bool motorway);
    /// Compares the texture of the road; arguments as in GroundFlow.
    void compares(const Image& image, float pitch_offset, float ahead, float turn);
    void pauses() { flow_.reset(); }

    /// While no witness has said anything, the search for the lines takes turns between the claim and what is known
    /// without it: with a pose that is wrong by ten degrees they are never found. True if it is the others' turn.
    bool stepsBack() const;

    /// Call once per picture. True once the claim is confirmed. `known` is the claim with its uncertainty, without SIZE if the height
    /// is wrong; `seen` is what the witnesses said.
    bool confirmed(Belief& known, Belief& seen);

private:
    /// What one witness says, as difference to the claim. ROLL is not used.
    struct Word { bool given = false; double off[UNKNOWNS] = {}; };
    Word lines(size_t latest) const;
    Word road(Belief& all) const;
    bool aim(const Word& lines, const Word& road);

    bool       open_ = false;
    bool       aimed_ = false;                ///< `pose_` has another angle than `claimed_`
    CameraPose pose_, claimed_;
    std::vector<float> pitch_, yaw_;          ///< Of the last vanishing points, about four seconds
    int        lanes_ = 0, odd_ = 0;          ///< Pictures in which the own lane was as wide as lanes are, and others
    GroundFlow flow_;
    GroundSum  ground_;
    std::vector<GroundShift> shifts_;
    int        waited_ = 0;                   ///< Pictures since the start
    int        compared_ = 0, found_ = 0;     ///< Comparisons, and those in which the road was where the claim expects it
};

/// A position that was right once. The phone comes back to about the same one.
Belief usual(const CameraPose& p);

} // namespace calib
} // namespace miles

#endif
