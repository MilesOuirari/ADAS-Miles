#ifndef MILES_SIGNS_HPP
#define MILES_SIGNS_HPP

#include "miles/types.hpp"
#include <memory>

namespace miles {

/// One traffic sign seen in one picture.
struct SignSighting {
    int   kmh   = 0;          ///< 5..130, or -1 for "all restrictions end" / "limit ends"
    float score = 0;
    Box   box;
    bool  wet_plate = false;  ///< Extra plate "when wet" directly below
    bool  town  = false;      ///< Yellow sign where a town begins (kmh 50) or ends (-1)
};

/// Reads European speed limit signs and the yellow town signs of Germany. A limit only becomes active after several
/// sightings agree and the sign has been passed on our side of the road.
class SignReader {
public:
    SignReader();
    ~SignReader();

    bool load(const std::string& model_path, int threads);
    void reset();

    /// `ego` supplies the driven distance. Call with every analysed picture.
    SpeedLimit update(const Image& image, const EgoMotion& ego, const CameraPose& pose);

    const std::vector<SignSighting>& sightings() const;   ///< Of the last picture

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace miles

#endif
