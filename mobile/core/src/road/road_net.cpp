#include "miles/road_net.hpp"
#include "miles/log.hpp"
#include "miles/net.hpp"
#include "road_net_input.hpp"
#include "road_net_output.hpp"
#include <algorithm>
#include <cmath>
#include <deque>
#include <vector>

namespace miles {
namespace {

constexpr size_t kHeights = 40, kFewest = 5;               // looks for one estimate of the height
constexpr float  kLeast = 0.75f, kMost = 1.4f;             // beyond is an error, not a high windscreen

enum Part { LANES, LANE_CHANCES, EDGES, LEADS, LEAD_CHANCES, MOTION, GROUND, PARTS };
struct Expected { const char* name; size_t size; };
constexpr Expected kExpected[PARTS] = {{"lane_lines", 528}, {"lane_lines_prob", 8}, {"road_edges", 264}, {"lead", 144},
                                       {"lead_prob", 3}, {"pose", 12}, {"road_transform", 12}};

} // namespace

struct RoadNet::Impl {
    Net net;
    bool ready = false;
    int near = -1, wide = -1;
    int parts[PARTS] = {};
    road_net::Memory memory;
    std::deque<float> heights;

    bool describe() {
        near = net.input("img");
        wide = net.input("big_img");
        for (int i : {near, wide}) {
            if (i < 0) return false;
            const NetMap& m = net.inputs()[static_cast<size_t>(i)];
            if (m.rows != road_net::kRows || m.columns != road_net::kColumns || m.channels != 2 * road_net::kPlanes) return false;
        }
        for (int p = 0; p < PARTS; ++p) {
            parts[p] = net.output(kExpected[p].name);
            if (parts[p] < 0 || net.outputs()[static_cast<size_t>(parts[p])].size() != kExpected[p].size) return false;
        }
        return true;
    }

    /// The network guesses all sizes from a usual height of the lens. Its guess is steady, so many looks count.
    float height(float assumed, const CameraPose& pose) {
        if (assumed > 0.5f && assumed < 4) heights.push_back(assumed);
        if (heights.size() > kHeights) heights.pop_front();
        if (!pose.valid || heights.size() < kFewest) return road_net::kUsualHeight;
        std::vector<float> h(heights.begin(), heights.end());
        const auto middle = h.begin() + static_cast<std::ptrdiff_t>(h.size() / 2);
        std::nth_element(h.begin(), middle, h.end());
        return std::min(std::max(pose.height / *middle, kLeast), kMost);
    }
};

RoadNet::RoadNet() : impl_(std::make_unique<Impl>()) {}
RoadNet::~RoadNet() = default;

bool RoadNet::load(const std::string& path, int threads) {
    Impl& m = *impl_;
    reset();
    m.ready = m.net.open(path, threads) && m.describe();
    if (!m.ready) logError("road net: %s cannot be used", path.c_str());
    return m.ready;
}

bool  RoadNet::loaded() const { return impl_->ready; }
float RoadNet::milliseconds() const { return impl_->ready ? impl_->net.milliseconds() : 0; }

void RoadNet::reset() {
    impl_->memory.clear();
    impl_->heights.clear();
}

bool RoadNet::run(const Picture& picture, const CameraPose& pose, RoadLook& out) {
    Impl& m = *impl_;
    if (!m.ready) return false;
    road_net::Seen now;
    if (!road_net::look(picture, pose, now)) return false;
    const road_net::Seen* before = m.memory.add(std::move(now));
    if (!before) return false;
    const road_net::Seen& newest = m.memory.newest();
    road_net::fill(before->near, newest.near, m.net.in(m.near));
    road_net::fill(before->wide, newest.wide, m.net.in(m.wide));
    if (!m.net.run()) return false;

    const float* parts[PARTS];
    for (int p = 0; p < PARTS; ++p) {
        parts[p] = m.net.out(m.parts[p]);
        for (size_t i = 0; i < kExpected[p].size; ++i) if (!std::isfinite(parts[p][i])) return false;
    }
    const road_net::Raw raw{parts[LANES], parts[LANE_CHANCES], parts[EDGES], parts[LEADS], parts[LEAD_CHANCES], parts[MOTION], parts[GROUND]};
    out.t = picture.t;
    road_net::read(raw, m.height(road_net::assumedHeight(raw), pose), static_cast<float>(newest.t - before->t), out);
    return true;
}

} // namespace miles
