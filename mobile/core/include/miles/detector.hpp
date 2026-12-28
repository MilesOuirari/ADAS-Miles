#ifndef MILES_DETECTOR_HPP
#define MILES_DETECTOR_HPP

#include "miles/surroundings.hpp"
#include "miles/types.hpp"
#include <memory>

namespace miles {

/// Finds road users in a picture with a neural network (see net.hpp).
/// Not thread-safe: use one instance per thread.
class Detector {
public:
    Detector();
    ~Detector();

    /// `model_path`: the users network (models/users) or a plain YOLOX with COCO classes, which gives neither
    /// directions, sizes nor traffic lights. Both made by models/convert. Returns false and logs on error.
    /// For "x_large.tflite", "x.tflite" beside it works on the CPU as long as the chip for the large one is not ready.
    bool load(const std::string& model_path, int threads);
    bool loaded() const;

    /// Optional: a small network (models/facing) that takes a closer look at up to `most` road users of every picture
    /// and tells their direction and size much better. The nearest come every time, the others in turn.
    /// An empty path ends that.
    bool loadFacing(const std::string& model_path, int threads, int most);

    /**
     * Looks at the whole picture and, when `road_crop` has an area, once more at
     * that part in higher resolution. Results of both looks are merged; every
     * road user appears once.
     */
    std::vector<Detection> run(const Image& image, const Box& road_crop = {});

    /// False if the network gave no answer in the last run(): then the road is unknown, not empty.
    bool sees() const;

    /// Traffic lights of the last run(), from both looks. Always empty if the network does not know them.
    const std::vector<SeenLight>& lights() const;
    bool knowsLights() const;

    /// The part of the picture that shows the road far ahead.
    static Box roadCrop(const Intrinsics& cam, const CameraPose& pose, float curvature);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace miles

#endif
