#include "check.hpp"
#include "miles/road.hpp"
#include "miles/signs.hpp"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <functional>
#include <random>
#include <string>
#include <vector>

/// Whole way from pictures to the limit with the real network: a car drives through a
/// simple world with signs, whose pictures (*.ppm) were drawn with models/signs/artwork.py and boards.py.

using namespace miles;

namespace {

std::string here() {
    const std::string f = __FILE__;
    return f.substr(0, f.find_last_of("/\\") + 1);
}

struct Art {
    int w = 0, h = 0;
    std::vector<uint8_t> rgb;
    explicit Art(const std::string& name) {
        std::ifstream f(here() + name + ".ppm", std::ios::binary);
        std::string magic;
        int most = 0;
        f >> magic >> w >> h >> most;
        f.get();
        rgb.resize(static_cast<size_t>(w * h * 3));
        f.read(reinterpret_cast<char*>(rgb.data()), static_cast<std::streamsize>(rgb.size()));
        CHECK(magic == "P6" && f.good());
    }
};

struct Sign {
    std::string art;
    float ahead = 55, right = 4.0f, height = 2.4f, size = 0.6f;     ///< [m]
    std::string plate{};
    float speed = 0;                                                ///< On a lorry [m/s]
    bool  board = false;                                            ///< Rectangular, `size` is the height
};

Sign board(const std::string& art, float right = 5.0f, float size = 0.7f) { return {art, 55, right, 2.2f, size, "", 0, true}; }

class World {
public:
    SignReader reader;
    Intrinsics cam{1280, 720, 930, 930, 639.5f, 359.5f};
    CameraPose pose, look;                                  ///< Told to the reader, true one
    float      speed = 20, speed_sigma = 0.3f;
    double     t = 100;
    SpeedLimit limit;
    int        sightings = 0;

    World() {
        pose.valid = true;
        pose.progress = 1;
        pose.pitch = 0.04f;
        look = pose;
        CHECK(reader.load(here() + "../../../models/bundled/signs.tflite", 1));
    }

    /// Drives `metres`; signs stand at their `ahead` from the start of this call.
    void drive(double metres, const std::vector<Sign>& signs, float yaw_rate = 0, const std::function<void(const Image&)>& each = {}) {
        const double dt = 0.1;
        double x = 0;
        for (double from = t; x < metres; x += speed * dt, t += dt) {
            Image m = scene();
            for (const Sign& s : signs) paste(m, s, static_cast<float>(s.ahead + s.speed * (t - from) - x));
            m.t = t;
            EgoMotion ego;
            ego.speed = speed;
            ego.speed_sigma = speed_sigma;
            ego.yaw_rate = yaw_rate;
            limit = reader.update(m, ego, pose);
            sightings += static_cast<int>(reader.sightings().size());
            if (each) each(m);
        }
    }

private:
    std::mt19937 rng_{5};

    Image scene() {
        Image m;
        m.cam = cam;
        m.rgb.resize(static_cast<size_t>(cam.width * cam.height * 3));
        std::uniform_int_distribution<int> noise(-4, 4);
        for (int y = 0; y < cam.height; ++y) {
            for (int x = 0; x < cam.width; ++x) {
                const bool sky = y < 250, trees = !sky && y < 330, road = !sky && !trees && std::abs(x - 640) < (y - 300) * 2;
                const int  c[3] = {sky ? 180 : trees ? 60 : road ? 105 : 95, sky ? 195 : trees ? 80 : road ? 105 : 115, sky ? 215 : trees ? 45 : road ? 110 : 70};
                const int  n = noise(rng_) + (trees ? (x * 7 + y * 13) % 17 : 0);
                for (int k = 0; k < 3; ++k) m.rgb[static_cast<size_t>(3 * (y * cam.width + x) + k)] = static_cast<uint8_t>(std::clamp(c[k] + n, 0, 255));
            }
        }
        return m;
    }

    void paste(Image& m, const Sign& s, float ahead) const {
        const RoadView view{cam, look, 0};
        float u = 0, v = 0;
        if (ahead < 1.5f || !view.toPixel(ahead, s.right, s.height, u, v)) return;
        const float d = cam.fx * s.size / ahead;
        if (s.board) {
            const Art   a(s.art);
            const float w = d * static_cast<float>(a.w) / static_cast<float>(a.h);
            return blend(m, a, u - w / 2, v - d / 2, w, false);
        }
        blend(m, Art(s.art), u - d / 2, v - d / 2, d, true);
        if (!s.plate.empty()) blend(m, Art(s.plate), u - d / 2, v + 0.52f * d, d, false);
    }

    static void blend(Image& m, const Art& a, float x0, float y0, float width, bool round) {
        const float k = static_cast<float>(a.w) / width, high = static_cast<float>(a.h) / k;
        const int   n = std::clamp(static_cast<int>(std::ceil(k)), 2, 8);
        for (int y = std::max(0, static_cast<int>(y0)); y <= std::min(m.height() - 1, static_cast<int>(y0 + high)); ++y) {
            for (int x = std::max(0, static_cast<int>(x0)); x <= std::min(m.width() - 1, static_cast<int>(x0 + width)); ++x) {
                float sum[3] = {0, 0, 0}, cover = 0;
                for (int j = 0; j < n * n; ++j) {
                    const float px = (static_cast<float>(x) + (static_cast<float>(j % n) + 0.5f) / static_cast<float>(n) - x0) * k;
                    const float py = (static_cast<float>(y) + (static_cast<float>(j / n) + 0.5f) / static_cast<float>(n) - y0) * k;
                    const float half = 0.5f * static_cast<float>(a.w);
                    if (px < 0 || py < 0 || px >= static_cast<float>(a.w) || py >= static_cast<float>(a.h)) continue;
                    if (round && std::hypot(px - half, py - half) > 0.99f * half) continue;
                    const size_t at = 3 * (static_cast<size_t>(py) * static_cast<size_t>(a.w) + static_cast<size_t>(px));
                    for (size_t c = 0; c < 3; ++c) sum[c] += a.rgb[at + c];
                    cover += 1;
                }
                uint8_t* p = &m.rgb[3 * (static_cast<size_t>(y) * static_cast<size_t>(m.width()) + static_cast<size_t>(x))];
                const float all = static_cast<float>(n * n);
                for (int c = 0; c < 3; ++c) p[c] = static_cast<uint8_t>((sum[c] + (all - cover) * p[c]) / all);
            }
        }
    }
};

void aDrive() {
    World early;
    early.drive(40, {Sign{"limit_50", 55}});
    CHECK(early.limit.source == SignSource::NONE);           // seen, but still ahead of us
    CHECK(early.sightings > 5);
    World w;
    w.drive(75, {Sign{"limit_50", 55}});
    CHECK(w.limit.kmh == 50 && w.limit.source == SignSource::CAMERA && !w.limit.wet_only);
    CHECK(w.limit.confidence > 0.7f && w.limit.confidence <= 1.0f);
    NEAR(w.limit.distance, 20, 2.5);
    w.drive(75, {Sign{"limit_120", 55, 4.5f, 2.6f, 0.75f}});
    CHECK(w.limit.kmh == 120);
    w.drive(75, {Sign{"limit_80", 55, 4.0f, 2.8f, 0.6f, "plate_wet"}});
    CHECK(w.limit.kmh == 80 && w.limit.wet_only);
    w.drive(75, {Sign{"end", 55}});
    CHECK(w.limit.kmh == -1 && !w.limit.wet_only);
    w.drive(75, {Sign{"limit_50", 55, -4.0f}});              // left side only
    CHECK(w.limit.kmh == 50);
    w.drive(20, {}, 1.2f);                                   // sharp turn
    CHECK(w.limit.kmh == 0 && w.limit.source == SignSource::NONE);
}

void townSigns() {
    World w;
    w.drive(75, {Sign{"limit_80", 55}});
    CHECK(w.limit.kmh == 80);
    w.drive(40, {board("town")});
    CHECK(w.limit.kmh == 80);                                // still ahead of us
    CHECK(std::any_of(w.reader.sightings().begin(), w.reader.sightings().end(), [](const SignSighting& s) {
        return s.town && s.kmh == 50 && s.score > 0.5f && s.box.x1 - s.box.x0 > 1.2f * (s.box.y1 - s.box.y0);
    }));
    w.drive(75, {board("town")});
    CHECK(w.limit.kmh == 50 && w.limit.source == SignSource::CAMERA && !w.limit.wet_only);
    CHECK(w.limit.confidence > 0.7f && w.limit.confidence <= 1.0f);
    NEAR(w.limit.distance, 20, 2.5);
    w.drive(75, {board("town_end")});
    CHECK(w.limit.kmh == -1);
    w.drive(75, {board("town")});
    w.drive(75, {board("town_end", -5.0f)});                 // the back of the sign on the other side
    CHECK(w.limit.kmh == -1);
    w.drive(75, {board("town"), Sign{"limit_80", 55, 5.0f, 1.4f}});      // on one post
    CHECK(w.limit.kmh == 80);
    w.drive(75, {board("direction", 5.0f, 1.0f)});
    CHECK(w.limit.kmh == 80);
    w.speed = 34;                                            // 122 km/h: no town
    w.drive(80, {board("town")});
    CHECK(w.limit.kmh == 80);
}

void lookAlikes() {
    World w;
    w.drive(75, {Sign{"weight", 55}});
    CHECK(w.limit.kmh == 0);
    w.drive(75, {Sign{"no_overtaking", 55}});
    CHECK(w.limit.kmh == 0);
    w.drive(75, {});
    CHECK(w.limit.kmh == 0);
    // Stickers on a lorry: one we follow, one we overtake.
    w.drive(150, {Sign{"limit_80", 14, 0.7f, 1.3f, 0.22f, "", 20}});
    CHECK(w.limit.kmh == 0);
    w.drive(200, {Sign{"limit_80", 25, 3.4f, 1.1f, 0.22f, "", 15}});
    CHECK(w.limit.kmh == 0);
    CHECK(w.sightings > 0);
    // The pair of signs of a parallel road.
    w.drive(75, {Sign{"limit_50", 55, 9.0f}, Sign{"limit_50", 55, 14.5f}});
    CHECK(w.limit.kmh == 0);
}

/// "30 t" and "60 t" at a bridge are weights, although their numbers are limits, too.
void weightsLikeLimits() {
    for (const char* art : {"weight_30", "weight_60"}) {
        World w;
        w.drive(75, {Sign{"limit_80", 55}});
        w.drive(75, {Sign{art, 55}});
        CHECK(w.limit.kmh == 80);
        w.drive(75, {Sign{art, 55, 4.0f, 2.2f, 0.42f}});     // a small one
        CHECK(w.limit.kmh == 80);
        w.drive(75, {Sign{art, 55}, Sign{"limit_50", 55, 4.0f, 1.5f}});      // a real limit on the same pole
        CHECK(w.limit.kmh == 50);
    }
}

/// White boards at road works that show the way of the lanes, also with a round sign printed on one lane. Those are
/// not for everybody, so the limit from before stays.
void boardsForLanes() {
    World w;
    w.drive(75, {Sign{"limit_120", 55}});
    for (const char* art : {"lanes", "lanes_60", "lanes_end"}) {
        w.drive(75, {board(art, 4.5f, 1.6f)});
        CHECK(w.limit.kmh == 120);
    }
    w.drive(75, {board("lanes_60", 4.5f, 1.6f), Sign{"limit_80", 65}});        // the real sign behind it
    CHECK(w.limit.kmh == 80);
}

/// A 30 zone and its end, which is grey under black lines that cross the whole board. If the end is missed, the 30 stays though 50 is
/// allowed. The end of another zone looks alike, but the limit stays. The word below the ring is no plate that would make the sign void.
void zones() {
    World w;
    w.speed = 12;
    for (float right : {4.0f, 5.0f}) {
        w.drive(75, {board("zone", right, 0.84f)});
        CHECK(w.limit.kmh == 30);
        w.drive(75, {board("zone_end_parking", right, 0.84f)});
        CHECK(w.limit.kmh == 30);
        w.drive(75, {board("zone_end", right, 0.84f)});
        CHECK(w.limit.kmh == -1);
        w.drive(75, {board("zone", right, 0.6f)});
        CHECK(w.limit.kmh == 30);
        w.drive(75, {board("zone_end_20", right, 0.6f)});
        CHECK(w.limit.kmh == -1);
    }
}

/// The camera rests, for example because the phone is hot: a sign may stand on the way.
void pause() {
    World w;
    w.drive(75, {Sign{"limit_50", 55}});
    w.t += 4;
    w.drive(4, {});
    CHECK(w.limit.kmh == 50);
    w.t += 10;
    w.drive(4, {});
    CHECK(w.limit.kmh == 0 && w.limit.source == SignSource::NONE);
    w.drive(75, {Sign{"limit_80", 55}});
    CHECK(w.limit.kmh == 80);
    for (const Sign& s : {board("town"), Sign{"limit_50", 55}, Sign{"weight", 55}}) {
        w.drive(75, {Sign{"limit_80", 55}});
        w.drive(38, {s});
        CHECK(w.limit.kmh == 80);
        w.t += 4;                                            // we pass it meanwhile
        w.drive(4, {});
        CHECK(w.limit.kmh == (s.art == "weight" ? 80 : 0));
    }
}

void unknownMovement() {
    World w;
    w.speed_sigma = kInf;
    w.drive(75, {Sign{"limit_50", 55}});
    CHECK(w.sightings > 5);                                  // seen, but not judged
    CHECK(w.limit.source == SignSource::NONE);
}

void brokenInput() {
    World w;
    w.drive(75, {Sign{"limit_50", 55}});
    CHECK(w.limit.kmh == 50);
    EgoMotion ego;
    ego.speed = 20;
    ego.speed_sigma = 0.3f;
    const auto keeps = [&](const Image& m, const EgoMotion& e, const CameraPose& p) {
        return w.reader.update(m, e, p).kmh == 50;
    };
    Image m;
    m.t = w.t;
    CHECK(keeps(m, ego, w.pose));                            // empty
    m.cam = w.cam;
    m.rgb.assign(100, 0);
    CHECK(keeps(m, ego, w.pose));                            // too little data
    m.rgb.assign(1280 * 720 * 3, 90);
    m.t = std::nan("");
    CHECK(keeps(m, ego, w.pose));
    m.t = w.t - 50;
    CHECK(keeps(m, ego, w.pose));                            // from the past
    NEAR(w.reader.update(m, ego, w.pose).distance, w.limit.distance, 0.01);
    m.t = w.t;
    CameraPose odd = w.pose;
    for (float v : {std::nanf(""), kInf, -kInf, 1e30f, 3.0f, -3.0f}) {
        odd.pitch = odd.yaw = odd.roll = v;
        CHECK(keeps(m, ego, odd));
        odd.height = v;
        CHECK(keeps(m, ego, odd));
        EgoMotion e = ego;
        e.pitch_offset = v;
        CHECK(keeps(m, e, w.pose));
    }
    EgoMotion bad = ego;
    bad.speed = std::nanf("");
    CHECK(keeps(m, bad, w.pose));
    bad = ego;
    bad.yaw_rate = kInf;
    CHECK(keeps(m, bad, w.pose));
    m.cam = {1 << 20, 1 << 20, 900, 900, 0, 0};
    CHECK(keeps(m, ego, w.pose));
    m.cam = {-1280, -720, 900, 900, 0, 0};
    CHECK(keeps(m, ego, w.pose));

    World blind;                                             // the mount never becomes known
    blind.pose.pitch = std::nanf("");
    blind.look.pitch = 0.04f;
    blind.drive(75, {Sign{"limit_50", 55}});
    CHECK(blind.limit.kmh == 50);

    w.reader.reset();
    CHECK(w.reader.sightings().empty());
    w.drive(10, {});
    CHECK(w.limit.kmh == 0);
}

void noModel() {
    SignReader r;
    Image m;
    m.cam = {640, 480, 600, 600, 320, 240};
    m.rgb.assign(640 * 480 * 3, 100);
    CHECK(r.update(m, {}, {}).source == SignSource::NONE);
    CHECK(!r.load("", 1));
    CHECK(r.update(m, {}, {}).source == SignSource::NONE);
    CHECK(r.sightings().empty());
}

} // namespace

int main() {
    aDrive();
    townSigns();
    lookAlikes();
    weightsLikeLimits();
    boardsForLanes();
    zones();
    pause();
    unknownMovement();
    brokenInput();
    noModel();
    return REPORT();
}
