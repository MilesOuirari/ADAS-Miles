#include "miles/live_view.hpp"
#include <GLES3/gl3.h>
namespace miles {
struct LiveView::Impl {};
LiveView::LiveView(AssetLoader) {}
LiveView::~LiveView() = default;
bool LiveView::init() { return true; }
void LiveView::contextLost() {}
void LiveView::draw(const LiveState*, const ViewOptions&, int, int, float) { glClearColor(0.05f, 0.07f, 0.1f, 1); glClear(GL_COLOR_BUFFER_BIT); }
int LiveView::paintCount() { return 1; }
} // namespace miles
