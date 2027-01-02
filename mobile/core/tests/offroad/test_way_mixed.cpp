/// SLAM and GPS together in a gorge: GPS is gone for some minutes, SLAM goes on with its drift, and then GPS says that it was off.
#include "check.hpp"
#include "offroad/ways.hpp"
#include <cstdio>

using namespace ways;

namespace {

struct Hole { const char* name; double from, to; bool again; };      ///< Without GPS between two shares of the way; on the way back there too

struct Sum { std::vector<double> across, arrow, shown, ended, longest; int arrived = 0; };

Sum drive(const Hole& h) {
    Sum s;
    for (unsigned seed = 1; seed <= 7; ++seed) {
        Rig r(seed);
        Drifting drift;
        if (seed % 2) drift.drift = -drift.drift;
        r.slam = drift;
        const double length = 1000;
        r.stand(5);
        r.look = [&] { const double part = r.car.way / length; r.car.gps_on = !(part > h.from && part < h.to); };
        r.follow(winding(length, seed), 4);
        r.turnRound();
        r.way.goBack(true);
        ByArrow b;
        b.sees = true;
        int dark = 0, longest = 0;
        b.drive(r, 4, 1.5 * length, [&](const WayGuide& g) {
            const double part = r.out.p[b.at][2] / r.out.length();
            r.car.gps_on = h.to > 1 ? r.car.way > r.out.length() + 40 : !(h.again && part > h.from && part < h.to);
            dark = g.state == WayState::UNSURE ? dark + 1 : 0;
            longest = std::max(longest, dark);
        });
        s.across.push_back(b.across.at(0.9));
        s.arrow.push_back(b.arrow.at(0.98));
        s.shown.push_back(static_cast<double>(b.shown) / b.looks);
        s.longest.push_back(longest * 0.1);
        s.ended.push_back(b.ended);
        s.arrived += b.ended >= 0;
    }
    for (auto* v : {&s.across, &s.arrow, &s.shown, &s.longest, &s.ended}) std::sort(v->begin(), v->end());
    return s;
}

} // namespace

int main() {
    const Hole holes[] = {{"gone from 30 % on, back after turning round", 0.3, 2, false}, {"gone from 30 to 80 %", 0.3, 0.8, false}, {"gone from 30 to 80 %, on the way back too", 0.3, 0.8, true}};
    for (const Hole& h : holes) {
        const Sum s = drive(h);
        std::printf("%-44s middle (worst) of 7: across %.1f (%.1f) m in 90 %%, arrow %.0f (%.0f) deg in 98 %%, arrow shown %.0f (%.0f) %%, longest unsure %.0f (%.0f) s, arrived %d at %.0f (%.0f) m\n",
                    h.name, s.across[3], s.across[6], s.arrow[3], s.arrow[6], 100 * s.shown[3], 100 * s.shown[0], s.longest[3], s.longest[6], s.arrived, s.ended[3], s.ended[6]);
        // The plan gives no limits for this; without laying the part between its ends it was 5.1, 3.5, 5.8 m, 35, 30, 47 deg, and up to 31 s unsure.
        CHECK(s.arrived == 7 && s.across[3] < 4 && s.across[6] < 10 && s.arrow[3] < 35 && s.shown[0] > 0.98 && s.longest[6] < 3);
        CHECK(s.ended[3] < 20);                     // was 45 m: nothing was known about the first points
    }
    std::printf("-- GPS comes back while the car is parked, and only then the driver asks; he asks twice\n");
    for (unsigned seed = 1; seed <= 5; ++seed) {
        Rig r(seed);
        r.slam = Drifting();
        r.stand(5);
        r.look = [&] { r.car.gps_on = r.car.way < 200; };
        r.follow(winding(700, seed), 4);
        r.turnRound();
        r.look = {};
        r.car.gps_on = true;
        r.stand(20);
        const auto before = r.way.line();
        r.way.goBack(true);
        r.stand(1);
        r.way.goBack(false);
        r.way.goBack(true);
        r.stand(1);
        CHECK(r.way.guide(r.pose()).state == WayState::ON_WAY);
        const auto l = r.way.line();                // the recorded points stay, and the car is drawn on them
        bool same = l->points.size() == before->points.size();
        for (size_t i = 0; same && i < l->points.size(); ++i) same = l->points[i].x == before->points[i].x && l->points[i].y == before->points[i].y;
        CHECK(same);
        NEAR(std::hypot(l->car_x - l->points.back().x, l->car_y - l->points.back().y), 0, 8);
        ByArrow b;
        b.sees = true;
        CHECK(b.drive(r, 4, 1000));
        std::printf("across %.1f m in 90 %%, arrow %.0f deg in 98 %%, unsure in %d of %d looks\n", b.across.at(0.9), b.arrow.at(0.98), b.unsure, b.looks);
        CHECK(b.across.at(0.9) < 10 && b.unsure * 50 < b.looks);
    }
    return REPORT();
}
