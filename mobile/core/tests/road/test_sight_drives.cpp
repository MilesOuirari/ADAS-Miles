/**
 * Shows recorded drives (tools/drive/prepare_drive.py) to SightCheck, as they
 * are and with fog, sun, a wet or covered lens added to the real pictures.
 *
 *   MILES_DRIVES=<folder with drives> test_sight_drives       needs ffmpeg
 *
 * The recordings are too large for the repository; without them nothing is tested.
 */
#include "check.hpp"
#include "miles/picture.hpp"
#include "miles/road.hpp"
#include "test_motion_tables.hpp"
#include "test_sight_changes.hpp"
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <numeric>
#include <string>

using namespace miles;

namespace {

constexpr int kWidth = 1164, kHeight = 874;     // Camera of the recordings
constexpr float kFocal = 910;

struct Drive {
    std::string        name;
    std::vector<Image> pictures;                // 2.5 per second, reduced as in the app
    std::vector<float> speeds;
};

EgoMotion motion(float speed) {
    EgoMotion e;
    e.speed = speed;
    e.speed_sigma = 0.2f;
    return e;
}

struct Clean {
    int judged = 0, reduced = 0, blind = 0;     // Untouched pictures
    int nodding = 0;                            // Drives in which a nodding camera was noticed
};

/// Shows every picture to SightCheck, at 20 and at 5 per second, with and
/// without the pose. Keeps some of the pictures.
Drive read(const std::filesystem::path& folder, Clean& clean) {
    Drive d;
    d.name = folder.filename().string();
    const auto frames = recorded::table((folder / "frames.csv").string()), speed = recorded::table((folder / "truth_speed.csv").string());
    if (frames.empty() || speed.empty()) return d;
    const std::string command = "ffmpeg -nostdin -v error -threads 1 -f hevc -i \"" + (folder / "video.hevc").string() + "\" -f rawvideo -pix_fmt yuv420p -";
    std::FILE* pipe = popen(command.c_str(), "r");
    if (!pipe) return d;
    std::vector<uint8_t> yuv(static_cast<size_t>(kWidth) * kHeight * 3 / 2);
    CameraPose level;
    level.valid = true;
    SightCheck known, unknown, known_slow, unknown_slow, nodding;
    for (SightCheck* check : {&known, &known_slow, &nodding}) check->setPose(level);
    Visibility shaken;
    Image image;
    for (size_t i = 0; i < frames.size() && std::fread(yuv.data(), 1, yuv.size(), pipe) == yuv.size(); ++i) {
        Picture p;
        p.t = frames[i][0];
        p.width = kWidth;
        p.height = kHeight;
        p.cam = {kWidth, kHeight, kFocal, kFocal, (kWidth - 1) / 2.0f, (kHeight - 1) / 2.0f};
        p.y = yuv.data();
        p.u = p.y + kWidth * kHeight;
        p.v = p.u + kWidth * kHeight / 4;
        p.y_stride = kWidth;
        p.uv_stride = kWidth / 2;
        p.uv_step = 1;
        if (!convert(p, 640, image)) break;
        const float v = static_cast<float>(recorded::value(speed, p.t, 1));
        for (SightCheck* check : {&known, &unknown, &known_slow, &unknown_slow}) {
            if (i % 4 != 0 && (check == &known_slow || check == &unknown_slow)) continue;
            const Sight s = check->update(image, motion(v)).sight;
            ++clean.judged;
            clean.reduced += s == Sight::REDUCED;
            clean.blind += s == Sight::BLIND;
            if (s != Sight::GOOD) std::printf("  %s, picture %zu: sight %d\n", d.name.c_str(), i, static_cast<int>(s));
        }
        if (i % 8 == 0) { d.pictures.push_back(image); d.speeds.push_back(v); }
        if (i >= 400 && i < 600) {              // 1.5 degrees up and down, about 7 times per second
            change::move(image, 0, static_cast<int>(std::lround(image.cam.fy * 0.026 * std::sin(2.3 * static_cast<double>(i)))));
            shaken = nodding.update(image, motion(v));
        }
    }
    clean.nodding += shaken.sight != Sight::GOOD && shaken.reason == SightReason::SHAKING;
    pclose(pipe);
    return d;
}

struct Shares { double good = 0, blind = 0, right = 0; double noticed = 0, back = 0; };

/// The change is there from 15 to 35 s. Shares are of the time from 25 s on, `right`
/// is the share of what was noticed that has the expected reason; times are medians.
Shares apply(const std::vector<Drive>& drives, const char* name, SightReason reason, const std::function<void(Image&)>& change) {
    CameraPose level;
    level.valid = true;
    int n = 0, good = 0, blind = 0, right = 0;
    std::vector<double> noticed, back;
    for (const Drive& d : drives) {
        SightCheck check;
        check.setPose(level);
        double first = -1, last = -1;
        for (size_t i = 0; i < d.pictures.size(); ++i) {
            Image im = d.pictures[i];
            const double t = im.t - d.pictures[0].t;
            const bool on = t >= 15 && t < 35;
            if (on) change(im);
            const Visibility v = check.update(im, motion(d.speeds[i]));
            const bool bad = v.sight != Sight::GOOD;
            if (on && bad && first < 0) first = t - 15;
            if (t >= 35 && !bad && last < 0) last = t - 35;
            if (!on || t < 25) continue;
            ++n;
            good += !bad;
            blind += v.sight == Sight::BLIND;
            right += bad && v.reason == reason;
        }
        noticed.push_back(first < 0 ? 99 : first);
        if (first >= 0) back.push_back(last < 0 ? 99 : last);
    }
    const auto median = [](std::vector<double>& x) { std::sort(x.begin(), x.end()); return x.empty() ? 0 : x[x.size() / 2]; };
    Shares s;
    s.good = double(good) / n;
    s.blind = double(blind) / n;
    s.right = double(right) / std::max(1, n - good);
    s.noticed = median(noticed);
    s.back = median(back);
    std::printf("%-22s good %3.0f %%, reduced %3.0f %%, blind %3.0f %%; right reason %3.0f %%; noticed after %.1f s, gone after %.1f s\n",
                name, 100 * s.good, 100 * (1 - s.good - s.blind), 100 * s.blind, 100 * s.right, s.noticed, s.back);
    return s;
}

double brightness(const Image& im) {
    return std::accumulate(im.gray.begin(), im.gray.end(), 0.0) / static_cast<double>(im.gray.size());
}

} // namespace

int main() {
    const char* folder = std::getenv("MILES_DRIVES");
    if (!folder) {
        std::printf("skipped: MILES_DRIVES is not set\n");
        return 0;
    }
    std::vector<Drive> drives;
    Clean clean;
    for (const auto& entry : std::filesystem::directory_iterator(folder)) {
        Drive d = read(entry.path(), clean);
        CHECK(d.pictures.size() > 100);
        if (d.pictures.size() > 100) drives.push_back(std::move(d));
    }
    CHECK(!drives.empty());
    if (drives.empty()) return REPORT();
    std::printf("%zu drives, %d judgements: %d reduced, %d blind; nodding camera noticed in %d drives\n",
                drives.size(), clean.judged, clean.reduced, clean.blind, clean.nodding);
    CHECK(clean.blind == 0);
    CHECK(clean.reduced < clean.judged / 200);
    CHECK(clean.nodding == static_cast<int>(drives.size()));

    const auto fog = [](double visibility) {
        return [visibility](Image& im) { change::fog(im, visibility, std::min(200.0, 1.8 * brightness(im) + 20)); };
    };
    const auto sun = [](double strength) { return [strength](Image& im) { change::sun(im, 0.5, 0.38, strength); }; };
    const auto wet = [](double sigma) { return [sigma](Image& im) { change::blur(im, sigma); }; };
    const auto even = [](double level) {
        return [level](Image& im) { change::eachPixel(im, [&](int, int, double) { return level; }); change::noise(im, 3, static_cast<unsigned>(im.t * 10)); };
    };
    Shares s = apply(drives, "fog, 300 m", SightReason::LOW_CONTRAST, fog(300));
    CHECK(s.blind < 0.05);
    s = apply(drives, "fog, 150 m", SightReason::LOW_CONTRAST, fog(150));
    CHECK(s.good < 0.1 && s.blind < 0.2 && s.right > 0.9 && s.noticed < 5 && s.back < 6);
    s = apply(drives, "fog, 40 m", SightReason::LOW_CONTRAST, fog(40));
    CHECK(s.good < 0.01 && s.blind > 0.5 && s.right > 0.8);
    s = apply(drives, "low sun", SightReason::GLARE, sun(1));
    CHECK(s.good < 0.5 && s.right > 0.9);
    s = apply(drives, "low sun, wet glass", SightReason::GLARE, sun(2));
    CHECK(s.good < 0.01 && s.blind > 0.4 && s.right > 0.7);
    s = apply(drives, "slightly soft", SightReason::LOW_CONTRAST, wet(1.5));
    CHECK(s.good > 0.9);
    s = apply(drives, "blurred, 3 px", SightReason::LOW_CONTRAST, wet(3));
    CHECK(s.good < 0.1 && s.blind < 0.3);
    s = apply(drives, "blurred, 6 px", SightReason::LOW_CONTRAST, wet(6));
    CHECK(s.good < 0.01 && s.blind > 0.8);
    s = apply(drives, "black", SightReason::COVERED, even(0));
    CHECK(s.blind > 0.99 && s.right > 0.8 && s.noticed < 8);
    s = apply(drives, "even gray", SightReason::COVERED, even(110));
    CHECK(s.blind > 0.99 && s.right > 0.8 && s.noticed < 8);
    s = apply(drives, "finger, 1/2 of width", SightReason::COVERED, [](Image& im) { change::cover(im, 0.5, 0.6, 0.25, 60); });
    CHECK(s.good < 0.3 && s.right > 0.7);
    s = apply(drives, "finger, 4/5 of width", SightReason::COVERED, [](Image& im) { change::cover(im, 0.5, 0.5, 0.4, 60); });
    CHECK(s.good < 0.01 && s.right > 0.5);
    return REPORT();
}
