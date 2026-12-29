#include "miles/surroundings.hpp"
#include "miles/log.hpp"
#include "miles/net.hpp"
#include "letterbox.hpp"
#include "scene_field.hpp"
#include "yolox.hpp"

namespace miles {

struct SceneReader::Impl {
    Net net;
    Letterbox letterbox;
    bool ready = false;

    const NetMap& map(const char* name) const { return net.outputs()[static_cast<size_t>(net.output(name))]; }

    bool fits() const {
        if (net.inputs().size() != 1 || net.output("surface") < 0) return false;
        const NetMap &in = net.inputs()[0], &out = map("surface");
        if (net.output("range") >= 0) {
            const NetMap& far = map("range");
            if (far.channels != 4 || far.rows != out.rows || far.columns != out.columns) return false;
        }
        return in.channels == 3 && in.rows >= 64 && in.columns >= 64 && out.channels == scene::kNumbers &&
               out.rows * scene::kStep == in.rows && out.columns * scene::kStep == in.columns;
    }
};

SceneReader::SceneReader() : impl_(std::make_unique<Impl>()) {}
SceneReader::~SceneReader() = default;

bool SceneReader::load(const std::string& model_path, int threads) {
    impl_->ready = impl_->net.open(model_path, threads);
    if (impl_->ready && !impl_->fits()) {
        logError("scene: not a network for street scenes");
        impl_->ready = false;
    }
    return impl_->ready;
}

bool SceneReader::loaded() const { return impl_->ready; }
int  SceneReader::width() const { return impl_->ready ? impl_->net.inputs()[0].columns : 0; }

bool SceneReader::run(const Image& image, SceneLook& out) {
    out = {};
    const int w = image.width(), h = image.height();
    if (!loaded() || w < 32 || h < 32) return false;
    Net& net = impl_->net;
    const NetMap in = net.inputs()[0], field = impl_->map("surface");
    // Nothing is known here about the tilt of the camera: the horizon is near the middle of the picture.
    const Part part = yolox::wholeView(w, h, in.columns, in.rows, static_cast<float>(h) / 2);
    const float gamma = nightGamma(brightness(image, part));
    const float step = impl_->letterbox.fill(image, part, in.columns, in.rows, gamma, net.in(0));
    if (step <= 0 || !net.run()) return false;
    scene::read(net.out(net.output("surface")), field.rows, field.columns, out);
    if (net.output("range") >= 0) scene::readRange(net.out(net.output("range")), step, out);
    // Edges of the picture lie half a pixel before the middle of its first pixel.
    const float left = static_cast<float>(part.x) - 0.5f, top = static_cast<float>(part.y) - 0.5f;
    out.area = {left, top, left + static_cast<float>(in.columns) * step, top + static_cast<float>(in.rows) * step};
    scene::blank(out, {left, top, left + static_cast<float>(part.width), top + static_cast<float>(part.height)});
    return true;
}

} // namespace miles
