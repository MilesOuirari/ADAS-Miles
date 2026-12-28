#include "miles/demo.hpp"
#include "alerts.hpp"
#include "app/Simulation.hpp"
#include "sensor.hpp"
#include "town.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <mutex>
#include <random>

namespace miles {
namespace {

constexpr float  kStep     = adas::Simulation::kStep;
constexpr int    kMaxSteps = 20;        ///< Per call, so that no picture waits for the simulator
constexpr double kMaxBack  = 0.5;       ///< Display and user interface ask with slightly different times [s]
constexpr double kLookAgain = 0.19;     ///< The street around is new this often [s]
constexpr float  kLensToBumper = 1.70f;
constexpr float  kPi       = 3.14159265f;

/// The first round shows what the app can do; later rounds come in random order.
constexpr std::array<adas::ScenarioType, 8> kFirstRound{
    adas::ScenarioType::LANE_CHANGE,  adas::ScenarioType::EMERGENCY_BRAKE, adas::ScenarioType::CITY_DRIVING,
    adas::ScenarioType::HIGHWAY_MERGE, adas::ScenarioType::PEDESTRIAN_CROSSING, adas::ScenarioType::HIGHWAY_CRUISE,
    adas::ScenarioType::INTERSECTION, adas::ScenarioType::TRAFFIC_JAM};

demo::Land landOf(adas::ScenarioType t) {
    switch (t) {
        case adas::ScenarioType::CITY_DRIVING:
        case adas::ScenarioType::INTERSECTION:
        case adas::ScenarioType::PEDESTRIAN_CROSSING:
        case adas::ScenarioType::TRAFFIC_JAM:     return demo::Land::TOWN;
        case adas::ScenarioType::EMERGENCY_BRAKE: return demo::Land::COUNTRY;
        default:                                  return demo::Land::MOTORWAY;
    }
}

float smooth(float u) { u = std::clamp(u, 0.0f, 1.0f); return u * u * (3 - 2 * u); }
float mix(float a, float b, float t) { return a + (b - a) * t; }

/// One scenario of the simulator, ready to run.
struct Scene {
    adas::Simulation                       sim;
    adas::ReceiverPort<adas::EgoState>     ego;
    adas::ReceiverPort<adas::ObjectList>   objects;
    adas::ReceiverPort<adas::RoadGeometry> road;
    adas::ReceiverPort<adas::RoadFeatures> features;
    adas::ScenarioType                     type;

    float speed() const { return ego.read().speed_kph / 3.6f; }
    float front() const { return ego.read().world_y + 0.5f * adas::kEgoLength; }
    float lens() const { return front() - kLensToBumper; }
};

/// Null if the simulator does not start.
std::unique_ptr<Scene> prepare(adas::ScenarioType type, uint32_t seed) {
    namespace id = adas::signal;
    auto s = std::make_unique<Scene>();
    s->type = type;
    if (!s->sim.init()) return nullptr;
    adas::SignalBus& bus = s->sim.bus();
    if (!bus.connectReceiver(id::EGO_STATE, s->ego) || !bus.connectReceiver(id::OBJECT_LIST, s->objects) ||
        !bus.connectReceiver(id::ROAD_GEOMETRY, s->road) || !bus.connectReceiver(id::ROAD_FEATURES, s->features)) return nullptr;
    s->sim.scenario().setAutoCycle(false);
    s->sim.scenario().setSeed(seed);
    s->sim.scenario().setScenario(static_cast<int>(type));
    s->sim.step();                              // places everybody
    return s;
}

/// One step along the own way.
void moveOn(demo::Place& p, float speed, float yaw_rate) {
    const double step = static_cast<double>(kStep), half = 0.5 * static_cast<double>(yaw_rate) * step, way = static_cast<double>(speed) * step;
    p.u += way * std::cos(p.turned + half);
    p.v += way * std::sin(p.turned + half);
    p.turned += 2 * half;
}

/// Drive from one scene of the simulator to the next: an empty slip road on
/// which the speed changes, because the simulator starts every scene anew.
struct Link {
    float time = 0, duration = 0;            ///< [s]
    float speed_from = 0, speed_to = 0;      ///< [m/s]
    float bend_from = 0, bend = 0;           ///< Curvature at the start and in the middle [1/m]
    float offset = 0;                        ///< Own place in the lane at the start [m]
    float at() const { return time / duration; }
    float speed() const { return mix(speed_from, speed_to, smooth(at())); }
    float curvatureAt(float u) const {
        const float s = std::sin(kPi * std::clamp(u, 0.0f, 1.0f));
        return bend_from * (1 - smooth(3 * u)) + bend * s * s;
    }
};

} // namespace

struct DemoDrive::Impl {
    explicit Impl(uint32_t seed) : random(seed), sensor(seed), town(seed) {
        adas::Logger::setGlobalLevel(adas::LogLevel::ERROR);
        state.demo = true;
        state.pose.progress = 1;
        state.pose.valid = true;
        state.ego.speed_sigma = 0.1f;
        state.ego.gps_ok = state.ego.slope_valid = true;      // without a place: there is none
        state.ego.gps_accuracy = 5;
        round.assign(kFirstRound.begin(), kFirstRound.end());
        scene = nextScene();
        if (!scene) return;
        state.ego.speed = scene->speed();
        layScene(here);
        beginScene();
        advance();
    }

    std::mutex         mutex;
    std::mt19937       random;
    demo::Sensor       sensor;
    demo::Alerts       alerts;
    demo::Town         town;
    demo::Place        here;                  ///< Of the lens
    double             looked = 0;            ///< The street around was made at this time of ours [s]
    bool               new_road = true;       ///< Do not wait for the next turn

    double             offset = 0;            ///< Asked time minus our time [s]
    double             now    = 0;            ///< Our time: end of the last step [s]
    LiveState          state;                 ///< At `now`
    adas::ObjectList   everybody;             ///< Of the simulator, and people beside the road

    std::vector<adas::ScenarioType> round;    ///< Still to come
    std::unique_ptr<Scene> scene;             ///< Null if the simulator does not start
    float              scene_time = 0;
    float              slip       = 0;        ///< Own direction against the road, last step [rad]
    float              sign_after = 0;        ///< Speed limit signs beyond this place are new [m]
    bool               linking    = false;
    Link               link;

    std::unique_ptr<Scene> nextScene();
    void beginScene();
    void beginLink();
    void layScene(const demo::Place& at) {
        const adas::EgoState& ego = scene->ego.read();
        town.layRoad(scene->road.read(), scene->features.read(), landOf(scene->type), scene->lens(), ego.lane_x, ego.yaw, at);
    }
    bool sceneOver() const;
    void advance();
    void driveScene();
    void driveLink();
};

std::unique_ptr<Scene> DemoDrive::Impl::nextScene() {
    if (round.empty()) {
        round.assign(kFirstRound.begin(), kFirstRound.end());
        do std::shuffle(round.begin(), round.end(), random); while (scene && round.front() == scene->type);
    }
    const adas::ScenarioType type = round.front();
    round.erase(round.begin());
    return prepare(type, static_cast<uint32_t>(random()));
}

void DemoDrive::Impl::beginScene() {
    linking = false;
    scene_time = 0;
    sensor.newRoad();
    slip = scene->ego.read().yaw;
    sign_after = scene->front();
}

void DemoDrive::Impl::beginLink() {
    link = {};
    link.speed_from = state.ego.speed;
    link.bend_from  = state.lanes.curvature;
    link.offset     = std::clamp(-0.5f * (state.lanes.left.c0 + state.lanes.right.c0), -1.0f, 1.0f);
    const float from = scene->ego.read().lane_x;
    town.endRoad(scene->lens());
    scene = nextScene();
    if (!scene) return;
    link.speed_to = scene->speed();
    link.duration = 3.0f + 1.5f * std::fabs(link.speed_to - link.speed_from) / 2.6f;     // at most 2.6 m/s²
    const float fast = std::max({link.speed_from, link.speed_to, 9.0f});
    link.bend = (random() % 2 ? 1.0f : -1.0f) * std::min(1.2f / (fast * fast), 1 / 150.0f);
    // Lays the road for this way and the next scene at its end.
    std::vector<demo::Place> points{here};
    demo::Place at = here;
    float length = 0;
    for (Link w = link; w.time < w.duration;) {
        w.time += kStep;
        moveOn(at, w.speed(), w.curvatureAt(w.at()) * w.speed());
        length += w.speed() * kStep;
        if (length >= adas::kRoadSampleStep * static_cast<float>(points.size())) points.push_back(at);
    }
    demo::Place end = at;
    end.u += static_cast<double>(adas::kRoadSampleStep) * std::cos(at.turned);
    end.v += static_cast<double>(adas::kRoadSampleStep) * std::sin(at.turned);
    points.push_back(end);
    town.layLink(points, length, from, scene->ego.read().lane_x);
    layScene(at);
    new_road = true;
    sensor.lookAway();
    state.limit = {};                         // a new road: nobody knows the limit until the next sign
    linking = true;
}

/// A scene ends in a quiet moment: in the middle of a lane, no alert, nothing close by ahead.
bool DemoDrive::Impl::sceneOver() const {
    const float duration = scene->type == adas::ScenarioType::EMERGENCY_BRAKE ? 28.0f : 42.0f;
    if (scene_time < duration) return false;
    if (scene_time > duration + 25) return true;
    const LaneState& l = state.lanes;
    const Track* lead = state.lead();
    return l.valid && std::fabs(l.left.c0 + l.right.c0) < 0.4f && std::fabs(l.left.c1) < 0.01f &&
           state.alert.level == AlertLevel::NONE && state.ego.speed > 3 && !(lead && lead->x < 1.2f * state.ego.speed);
}

/// One step of the simulator's clock.
void DemoDrive::Impl::advance() {
    now += static_cast<double>(kStep);
    state.t = now;
    if (linking) driveLink(); else driveScene();
    EgoMotion& e = state.ego;
    e.heading = std::remainder(e.heading + e.yaw_rate * kStep, 2 * kPi);
    if (e.heading < 0) e.heading += 2 * kPi;
    state.limit.distance += e.speed * kStep;
    state.tracks  = sensor.tracks();
    state.lead_id = sensor.lead();
    const Track* lead = state.lead();
    state.headway = lead && e.speed > 1 ? std::max(lead->x, 0.0f) / e.speed : kInf;
    alerts.update(state, kStep);
    if (now - looked >= kLookAgain || new_road) {
        looked = now;
        new_road = false;
        state.around = town.look(now, now + offset, here);
    }
    if (linking ? link.time >= link.duration : sceneOver()) {
        if (linking) beginScene(); else beginLink();
    }
}

void DemoDrive::Impl::driveScene() {
    scene->sim.step();
    scene_time += kStep;
    const adas::EgoState& ego = scene->ego.read();
    EgoMotion& e = state.ego;
    const float before = e.speed;
    e.speed = ego.speed_kph / 3.6f;
    // A rigid car cannot change its acceleration at once, the simulated one can.
    e.accel += ((e.speed - before) / kStep - e.accel) * kStep / 0.15f;
    const float bend = adas::sampleRoad(scene->road.read(), ego.world_y).curvature;
    const float turn = bend * e.speed + (ego.yaw - slip) / kStep;
    slip = ego.yaw;
    e.yaw_rate += (turn - e.yaw_rate) * kStep / 0.12f;
    e.lateral = e.speed * e.yaw_rate;

    here = town.place(scene->lens(), ego.lane_x + (0.5f * adas::kEgoLength - kLensToBumper) * std::sin(slip), slip);
    if (now - looked >= kLookAgain) town.follow(scene->road.read(), scene->features.read());
    everybody = scene->objects.read();
    town.addPeople(everybody, ego.world_y, scene_time);

    sensor.look({ego, everybody, scene->road.read(), scene->features.read()}, e.yaw_rate, slip, kStep);
    state.lanes = sensor.lanes();

    const adas::RoadFeatures& f = scene->features.read();
    for (size_t i = 0; i < f.sign_count; ++i) {
        const adas::SpeedSign& sign = f.signs[i];
        if (sign.s <= sign_after || sign.s > scene->front()) continue;
        sign_after = sign.s;
        state.limit = {sign.value_kph, 0.95f, 0, false, SignSource::CAMERA};
    }
}

void DemoDrive::Impl::driveLink() {
    link.time += kStep;
    EgoMotion& e = state.ego;
    const float before = e.speed, u = link.at();
    e.speed    = link.speed();
    e.accel   += ((e.speed - before) / kStep - e.accel) * kStep / 0.15f;
    const float bend = link.curvatureAt(u);
    e.yaw_rate = bend * e.speed;
    moveOn(here, e.speed, e.yaw_rate);
    e.lateral  = e.speed * e.yaw_rate;

    // A single lane with a line on either side, seen as far as its bend is known.
    LaneState& l = state.lanes;
    const float change = (link.curvatureAt(u + 0.02f) - bend) / (0.02f * link.duration * std::max(e.speed, 3.0f));
    const float own = link.offset * (1 - smooth(2 * u));
    for (LaneLine* line : {&l.left, &l.right}) {
        *line = {(line == &l.left ? -0.5f : 0.5f) * l.width - own, 0, 0.5f * bend, change / 6, 4, 45, 0.95f, false};
    }
    l.left2.confidence = l.right2.confidence = 0;
    l.curvature = bend;
    l.valid = true;
}

DemoDrive::DemoDrive(uint32_t seed) : impl_(std::make_unique<Impl>(seed)) {}
DemoDrive::~DemoDrive() = default;

bool DemoDrive::stateAt(Time t, LiveState& out) {
    Impl& d = *impl_;
    if (!std::isfinite(t)) return false;
    const std::lock_guard<std::mutex> lock(d.mutex);
    if (!d.scene) return false;

    // After a long pause, or if the clock was set back, the drive goes on where it was.
    const double ahead = t - d.offset - d.now;
    const double most = kMaxSteps * static_cast<double>(kStep);
    if (ahead > most) d.offset += ahead - most;
    else if (ahead < -kMaxBack) d.offset += ahead;
    const double wanted = t - d.offset;
    while (d.now < wanted && d.scene) d.advance();

    if (d.state.around && std::fabs(d.state.around->t - d.offset - d.looked) > 1e-6) {      // the clock was changed
        auto same = std::make_shared<Surroundings>(*d.state.around);
        same->t = d.looked + d.offset;
        d.state.around = std::move(same);
    }
    out = d.state;
    out.t = t;
    // The last step is a little newer than asked for.
    const float back = static_cast<float>(wanted - d.now);
    for (Track& o : out.tracks) { o.x += o.vx * back; o.y += o.vy * back; }
    std::sort(out.tracks.begin(), out.tracks.end(), [](const Track& a, const Track& b) { return a.x < b.x; });
    out.ego.t = t;
    out.ego.speed += out.ego.accel * back;
    if (out.alert.level != AlertLevel::NONE) out.alert.since += d.offset;
    return true;
}

} // namespace miles
