/// A dark or smooth road shows only a few patches in every picture. Do they tell the height of the camera together,
/// and do wrong ones mislead them? Is the light of the own car taken for road?

#include "check.hpp"
#include "../../src/road/calibration_solver.hpp"
#include "road/test_lanes_scene.hpp"
#include <random>

using namespace miles;
using namespace miles::calib;

namespace {

using scene::kDegree;

/// Patches as the road would show them to a camera that sits elsewhere than believed.
struct Street {
    double height_off = 0, pitch_off = 0;   ///< Truth minus belief; the height as a share of it
    double way = 3;                         ///< Between two pictures [m]
    double wrong = 0;                       ///< Share of the patches that were found at a random place
    double dive = 0.002;                    ///< Nodding between two pictures, one standard deviation [rad]
    CameraPose believed;
    std::mt19937 random{7};

    std::vector<GroundShift> look(int patches) {
        std::uniform_real_distribution<double> even(0, 1);
        std::normal_distribution<double> usual(0, 1);
        const double h = believed.height, nod = dive * usual(random);
        std::vector<GroundShift> all;
        for (int i = 0; i < patches; ++i) {
            GroundShift s;
            const double x = 5 + 9 * even(random), y = -2.4 + 4.8 * even(random), far = x + way;
            s.x = static_cast<float>(x);
            s.y = static_cast<float>(y);
            s.way = static_cast<float>(way);
            double dx = -way * height_off + way * (2 * x + way) / h * pitch_off + far * far / h * nod + 0.04 * usual(random);
            double dy = way * y / h * pitch_off + 0.02 * usual(random);
            if (even(random) < wrong) { dx = 1.05 * (2 * even(random) - 1); dy = 0.3 * (2 * even(random) - 1); }
            s.dx = static_cast<float>(dx);
            s.dy = static_cast<float>(dy);
            s.match = 0.92f;
            s.sharp_x = s.sharp_y = 0.02f;
            all.push_back(s);
        }
        return all;
    }
};

Estimate known(const CameraPose& p) {
    Estimate e;
    e.mean[PITCH] = p.pitch; e.mean[YAW] = p.yaw; e.mean[ROLL] = p.roll; e.mean[SIZE] = std::log(p.height);
    e.sigma[PITCH] = 0.3 * kDegree; e.sigma[YAW] = 0.4 * kDegree; e.sigma[ROLL] = 2.5 * kDegree; e.sigma[SIZE] = 0.12;
    return e;
}

/// Height that one second of driving tells, as a share of the believed one; `sigma` is 1 if it tells nothing.
double tell(Street& s, int pictures, int patches, double& sigma) {
    GroundSum sum;
    for (int i = 0; i < pictures; ++i) sum.add(s.look(patches), s.believed, known(s.believed));
    Belief b;
    double size = 0;
    sigma = 1;
    if (!sum.belief(b) || !b.single(SIZE, size, sigma)) { sigma = 1; return 0; }
    return std::exp(size) / s.believed.height - 1;
}

void fewTellTogether() {
    for (const double off : {-0.2, -0.1, 0.0, 0.1, 0.2}) {
        Street s;
        s.height_off = off;
        double sigma;
        const double seen = tell(s, 10, 3, sigma);
        std::printf("height off by %+.0f %%, three patches in a picture: %+.1f %% +- %.1f\n", 100 * off, 100 * seen, 100 * sigma);
        CHECK(sigma < 0.08);
        NEAR(std::log(1 + seen), off, 0.05);
    }
}

void wrongOnesAreOutvoted() {
    int told = 0, misled = 0;
    for (unsigned seed = 1; seed <= 100; ++seed) {
        Street s;
        s.height_off = -0.15;
        s.wrong = 0.3;
        s.random.seed(seed);
        double sigma;
        const double seen = tell(s, 10, 3, sigma);
        told += sigma < 0.1;
        misled += sigma < 0.1 && std::fabs(std::log(1 + seen) + 0.15) > 0.08;
    }
    std::printf("three of ten patches wrong: %d of 100 seconds tell the height, %d of them wrongly\n", told, misled);
    CHECK(told > 60);
    CHECK(misled <= 3);
}

/// Reflections and noise agree with nothing, and that has to be noticed.
void onlyWrongOnes() {
    int told = 0;
    for (unsigned seed = 1; seed <= 200; ++seed) {
        Street s;
        s.wrong = 1;
        s.random.seed(seed);
        double sigma;
        tell(s, 10, 3, sigma);
        told += sigma < 0.1;
    }
    std::printf("only wrong patches: %d of 200 seconds tell a height\n", told);
    CHECK(told <= 6);
}

/// One patch in a picture is too little for a second, but not for three.
void waitsForMore() {
    Street s;
    s.height_off = 0.12;
    GroundSum sum;
    Belief b;
    double size = 0, sigma = 1;
    int seconds = 0;
    for (; seconds < 4; ++seconds) {
        for (int i = 0; i < 8; ++i) sum.add(s.look(1), s.believed, known(s.believed));
        if (sum.belief(b) && b.single(SIZE, size, sigma)) break;
        sum.next();
    }
    CHECK(seconds >= 1 && seconds < 3);
    NEAR(size - std::log(s.believed.height), 0.12, 0.05);
    sum.next();                                             // Used once, then forgotten
    CHECK(!sum.belief(b));
    CHECK(sum.pairs() == 0);
}

void nothingToSee() {
    GroundSum sum;
    CHECK(!sum.add({}, CameraPose(), known(CameraPose())));
    Belief b;
    CHECK(!sum.belief(b));
    Street s;
    s.height_off = 0.1;
    for (int i = 0; i < 200; ++i) sum.add(s.look(2), s.believed, known(s.believed));      // Nobody asks for long
    double size = 0, sigma = 0;
    CHECK(sum.belief(b) && b.single(SIZE, size, sigma));
    NEAR(size - std::log(s.believed.height), 0.1, 0.03);
}

/// The light of the own car lies on the road and goes along with it. Followed like a patch of the road it would seem to stay behind
/// as far as the search reaches, and that means a camera that sits much higher.
void ownLight() {
    int found = 0, road_found = 0;
    for (const bool lit : {true, false}) {
        scene::Car car;
        scene::Road road;
        road.asphalt = 25;
        road.grain = lit ? 0 : 10;
        if (lit) road.extra = [&car](double along, double across, double gray) {
            const double ahead = along - car.x - 5 + 0.2 * across * across;
            return gray + 20 * std::exp(-0.5 * ahead * ahead / (1.5 * 1.5));
        };
        GroundFlow flow;
        std::vector<GroundShift> shifts;
        for (int i = 0; i < 12; ++i) {
            car.move(0.1);
            if (!flow.update(car.look(road), car.pose, 0, static_cast<float>(0.1 * car.speed), 0, 0.3f, shifts)) continue;
            (lit ? found : road_found) += static_cast<int>(shifts.size());
        }
    }
    std::printf("own light: %d patches, road with texture: %d\n", found, road_found);
    CHECK(found == 0);
    CHECK(road_found > 50);
}

} // namespace

int main() {
    fewTellTogether();
    wrongOnesAreOutvoted();
    onlyWrongOnes();
    waitsForMore();
    nothingToSee();
    ownLight();
    return REPORT();
}
