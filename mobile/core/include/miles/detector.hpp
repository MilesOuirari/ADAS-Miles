#ifndef MILES_DETECTOR_HPP
#define MILES_DETECTOR_HPP

#include "miles/types.hpp"
#include <memory>

namespace miles {

/// Finds road users in a picture with a neural network (ONNX Runtime).
/// Not thread-safe: use one instance per thread.
class Detector {
public:
    Detector();
    ~Detector();

    /// `model_path` is a YOLOX model with COCO classes. Returns false and logs on error.
    bool load(const std::string& model_path, int threads);
    bool loaded() const;

    /**
     * Looks at the whole picture and, when `road_crop` has an area, once more at
     * that part in higher resolution. Results of both looks are merged; every
     * road user appears once.
     */
    std::vector<Detection> run(const Image& image, const Box& road_crop = {});

    /// The part of the picture that shows the road far ahead.
    static Box roadCrop(const Intrinsics& cam, const CameraPose& pose, float curvature);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace miles

#endif
