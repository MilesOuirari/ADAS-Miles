// Networks: real passes on the CPU, and the choice between chips with drivers that lie, hang, slow down and crash.
#include "../../src/base/net_state.hpp"
#include "../../src/base/net_watched.hpp"
#include "check.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <map>
#include <string>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

using namespace miles;

namespace {

const std::string kHere = std::string(__FILE__).substr(0, std::string(__FILE__).find_last_of('/'));
const std::string kSmall = kHere + "/small.tflite";
constexpr Way kNpu8{Chip::NPU, true}, kNpu{Chip::NPU, false}, kGpu{Chip::GPU, false}, kCpu8{Chip::CPU, true}, kCpu{Chip::CPU, false};

std::string folder() {
    char name[] = "/tmp/miles_net_XXXXXX";
    return mkdtemp(name);
}

/// How a made-up driver behaves.
struct Fake {
    int   ms = 4;
    bool  missing = false, abort_at_open = false, kill_at_open = false, hang_at_open = false;
    int   abort_at = -1, fail_at = -1, hang_at = -1, slow_from = -1, nan_at = -1;     // pass
    float wrong = 0;                                                     // added to every number
    bool  nan = false, frozen = false;                                   // always gives its first answer
};
std::map<std::string, Fake> fakes;
std::atomic<int> opened[5];

int number(Way w) { return w == kNpu8 ? 0 : w == kNpu ? 1 : w == kGpu ? 2 : w == kCpu8 ? 3 : 4; }

class FakeRunner final : public Runner {
public:
    FakeRunner(Way way, const Fake& fake) : fake_(fake) {
        inputs = {{"picture", 4, 6, 3}};
        outputs = {{"mean", 1, 1, 3}, {"half", 1, 1, 1}};
        const float step = way.bytes ? 0.5f : 0.0f;
        steps = {step, step};
    }
    bool run(const std::vector<std::vector<float>>& in, std::vector<std::vector<float>>& out) override {
        const int now = pass_++;
        if (now == fake_.abort_at) std::abort();
        if (now == fake_.hang_at) std::this_thread::sleep_for(std::chrono::seconds(30));
        std::this_thread::sleep_for(std::chrono::milliseconds(fake_.slow_from >= 0 && now >= fake_.slow_from ? 10 * fake_.ms : fake_.ms));
        if (now == fake_.fail_at) return false;
        if (fake_.frozen && now > 0) return true;
        for (size_t k = 0; k < 3; ++k) {
            float sum = 0;
            for (size_t i = k; i < in[0].size(); i += 3) sum += in[0][i];
            out[0][k] = sum / 24 + fake_.wrong;
        }
        out[1][0] = fake_.nan || now == fake_.nan_at ? std::nanf("") : out[0][0] / 2;
        return true;
    }
private:
    Fake fake_;
    int pass_ = 0;
};

std::unique_ptr<Runner> openFake(const std::string&, Way way, int, const NetHost&, std::string& problem) {
    ++opened[number(way)];
    const Fake f = fakes[wayName(way)];
    if (f.abort_at_open) std::abort();
    if (f.kill_at_open) raise(SIGKILL);
    if (f.hang_at_open) std::this_thread::sleep_for(std::chrono::seconds(30));
    if (f.missing) { problem = "no driver"; return nullptr; }
    return std::make_unique<FakeRunner>(way, f);
}

/// New phone: drivers as given, all others fast and right.
NetHost phone(const std::map<std::string, Fake>& given) {
    fakes = {{"CPU", {60}}, {"CPU int8", {30}}, {"GPU", {20}}, {"NPU", {1}}, {"NPU int8", {1}}};
    for (const auto& [name, fake] : given) fakes[name] = fake;
    for (auto& o : opened) o = 0;
    const NetHost host{"/lib", folder(), "app 1, build A"};
    setNetHost(host);
    replaceRunner(openFake);
    return host;
}

const NetTrial::Result* result(const std::vector<NetTrial::Result>& all, const std::string& way) {
    for (const auto& r : all) if (r.way == way) return &r;
    return nullptr;
}

std::string chosen(const std::vector<NetTrial::Result>& all) {
    for (const auto& r : all) if (r.chosen) return r.way;
    return "none";
}

bool waitFor(Net& net, Chip chip, int passes = 400) {
    for (int i = 0; i < passes; ++i) {
        if (!net.run()) return false;
        if (net.chip() == chip) return true;
    }
    return false;
}

float seconds(std::chrono::steady_clock::time_point since) {
    return std::chrono::duration<float>(std::chrono::steady_clock::now() - since).count();
}

/// Runs the trial in a process of its own; returns how it ended.
int trialElsewhere() {
    const pid_t child = fork();
    if (child == 0) { NetTrial::run(kSmall, 1, 0.05f, false); _exit(0); }
    int status = 0;
    waitpid(child, &status, 0);
    return status;
}

void testRealNetwork() {
    setNetHost({});
    replaceRunner({});
    Net net;
    CHECK(!net.loaded() && !net.run() && net.inputs().empty());
    CHECK(net.open(kSmall, 1));
    CHECK(net.inputs().size() == 1 && net.outputs().size() == 3);
    const NetMap& in = net.inputs()[0];
    CHECK(in.name == "picture" && in.rows == 4 && in.columns == 6 && in.channels == 3);
    const int mean = net.output("mean"), bright = net.output("bright"), whole = net.output("whole");
    CHECK(mean >= 0 && bright >= 0 && whole >= 0 && net.output("other") == -1);
    CHECK(net.outputs()[static_cast<size_t>(mean)].channels == 2 && net.outputs()[static_cast<size_t>(whole)].rows == 1);

    // Left half blue 100, right half red 200: the place and the channel must both be right.
    float* p = net.in(0);
    for (int y = 0; y < 4; ++y) for (int x = 0; x < 6; ++x) { float* c = p + (y * 6 + x) * 3; c[0] = x < 2 ? 100 : 0; c[1] = 0; c[2] = x >= 4 ? 200 : 0; }
    const auto right = [&](const float* m, const float* b, const float* w, double rounding) {
        NEAR(m[0], 100, 100 * rounding);
        NEAR(m[1], 0, 100 * rounding);
        NEAR(m[2 * 2 + 1], 200, 100 * rounding);
        NEAR(m[3 * 2 + 0], 100, 100 * rounding);
        NEAR(b[1], 0.5, rounding);
        NEAR(b[2 * 2 + 1], 1 / (1 + std::exp(-2.0)), rounding);
        NEAR(w[0], 100.0 / 3, 100 * rounding);
    };
    CHECK(net.run());
    right(net.out(mean), net.out(bright), net.out(whole), 0.01);
    CHECK(net.chip() == Chip::CPU && net.milliseconds() > 0);
    CHECK(netStatus()[0].way == "CPU int8");                       // nothing is known yet: the quick file

    std::string problem;
    const auto exact = openRunner(kSmall, kCpu, 1, {}, problem);
    CHECK(exact && exact->steps[0] == 0);
    if (!exact) return;
    std::vector<std::vector<float>> i{{p, p + 72}}, o{std::vector<float>(12), std::vector<float>(12), std::vector<float>(2)};
    CHECK(exact->run(i, o));
    const auto at = [&](int k) { return o[static_cast<size_t>(k)].data(); };
    right(at(mean), at(bright), at(whole), 0.001);
}

void testBrokenFiles() {
    const std::string dir = folder();
    Net net;
    CHECK(net.open(kSmall, 1));
    CHECK(!net.open(dir + "/none.tflite", 1) && !net.loaded() && !net.run());
    std::ifstream f(kSmall, std::ios::binary);
    const std::string good((std::istreambuf_iterator<char>(f)), {});
    const auto write = [&](const std::string& text) { std::ofstream(dir + "/x.tflite", std::ios::binary) << text; return dir + "/x.tflite"; };
    CHECK(!net.open(write(""), 1));
    CHECK(!net.open(write(std::string(5000, 'x')), 1));
    CHECK(!net.open(write(good.substr(0, good.size() / 2)), 1));
    CHECK(net.open(write(good), 1) && net.run());
}

void testChoice() {
    phone({});
    CHECK(NetTrial::needed(kSmall));
    auto all = NetTrial::run(kSmall, 1, 0.05f, false);
    CHECK(chosen(all) == "NPU");
    CHECK(all.size() == 4 && !result(all, "NPU int8"));           // 8 bits on the NPU are not needed
    CHECK(!NetTrial::needed(kSmall));
    for (const auto& r : all) CHECK(r.problem.empty() && r.ms > 0 && r.first_ms > 0 && r.error < 0.01f && r.net == "small.tflite");
    CHECK(result(all, "CPU")->ms >= 20);

    // The next start knows the answer: the CPU helps out until the NPU is ready.
    for (auto& o : opened) o = 0;
    Net net;
    CHECK(net.open(kSmall, 1) && opened[number(kGpu)] == 0);
    CHECK(waitFor(net, Chip::NPU));
    std::fill(net.in(0), net.in(0) + 72, 7.0f);
    CHECK(net.run());
    NEAR(net.out(0)[1], 7, 0.001);
    CHECK(net.milliseconds() < 16);
    const auto now = netStatus();
    CHECK(now.size() == 1 && now[0].net == "small.tflite" && now[0].way == "NPU" && now[0].ms > 0 && now[0].per_second > 0);
    std::this_thread::sleep_for(std::chrono::milliseconds(2100));
    CHECK(netStatus()[0].per_second == 0);                        // resting
    net = Net();
    CHECK(netStatus().empty());

    CHECK(NetTrial::run(kSmall, 1, 0.05f, false).size() == 4 && opened[number(kGpu)] == 0);
    NetTrial::forget(kSmall);
    all = NetTrial::run(kSmall, 1, 0.05f, true);                  // "Measure this phone"
    CHECK(all.size() == 5 && result(all, "NPU int8") && opened[number(kGpu)] == 1);

    // A small network: the CPU is quick enough, other chips are not even asked.
    NetTrial::forget(kSmall);
    fakes["CPU"].ms = 1;
    for (auto& o : opened) o = 0;
    all = NetTrial::run(kSmall, 1, 0.05f, false);
    CHECK(chosen(all) == "CPU" && opened[number(kGpu)] == 0 && opened[number(kNpu)] == 0 && !NetTrial::needed(kSmall));

    // Another build of the app or of Android: everything from the beginning.
    NetHost next = netHost();
    next.build = "app 2, build A";
    setNetHost(next);
    CHECK(NetTrial::needed(kSmall));
}

void testRefusals() {
    struct Case { std::map<std::string, Fake> drivers; const char* best; const char* refused; };
    Fake missing, wrong, slightly, nan, frozen, fails;
    missing.missing = true;
    wrong.wrong = 40;
    slightly.wrong = 0.4f;                    // less than one step of 0.5
    slightly.ms = 1;
    nan.nan = true;
    frozen.frozen = true;
    frozen.ms = 1;
    fails.fail_at = 6;
    const Case cases[] = {
        {{{"NPU", missing}}, "NPU int8", "NPU"},
        {{{"NPU", missing}, {"NPU int8", missing}}, "GPU", "NPU int8"},
        {{{"NPU", wrong}, {"NPU int8", wrong}}, "GPU", "NPU"},
        {{{"NPU", missing}, {"NPU int8", slightly}}, "NPU int8", nullptr},
        {{{"NPU", nan}, {"NPU int8", frozen}}, "GPU", "NPU int8"},
        {{{"NPU", fails}, {"NPU int8", fails}, {"GPU", wrong}}, "CPU int8", "GPU"},
    };
    for (const Case& c : cases) {
        phone(c.drivers);
        const auto all = NetTrial::run(kSmall, 1, 0.05f, false);
        CHECK(chosen(all) == c.best);
        if (c.refused) CHECK(result(all, c.refused) && !result(all, c.refused)->problem.empty());
        Net net;
        CHECK(net.open(kSmall, 1) && net.run());
    }
}

/// All networks at once, and a network that must not leave the CPU.
void testTogether() {
    phone({});
    NetTrial::run(kSmall, 1, 0.05f, false);
    Net net;
    for (auto& o : opened) o = 0;
    CHECK(net.open(kSmall, 1, Chip::CPU));
    for (int i = 0; i < 20; ++i) CHECK(net.run() && net.chip() == Chip::CPU);
    CHECK(net.open(kSmall, 1, Chip::GPU) && waitFor(net, Chip::GPU) && opened[number(kNpu)] == 0 && opened[number(kNpu8)] == 0);
    net = Net();

    auto all = NetTrial::together({{kSmall, 20}, {kSmall, 0}, {kSmall, 2, Chip::GPU}}, 1, 1.5f);
    CHECK(all.size() == 2);
    if (all.size() < 2) return;
    CHECK(all[0].net == "small.tflite" && all[0].ms > 0);
    NEAR(all[0].per_second, 20, 3);
    NEAR(all[1].per_second, 2, 0.8);
    all = NetTrial::together({{kSmall, 1000}}, 1, 1);             // more than the chip can do
    CHECK(all.size() == 1 && all[0].way == "NPU" && all[0].per_second < 1000 && all[0].per_second > 50);
    const auto begin = std::chrono::steady_clock::now();
    all = NetTrial::together({{kSmall, 20}}, 1, 60, [] { return true; });
    CHECK(std::chrono::steady_clock::now() - begin < std::chrono::seconds(5));
}

/// A chip that was disturbed once is not given up for ever.
void testSecondChance() {
    static std::atomic<int> tries;
    phone({});
    replaceRunner([](const std::string& path, Way way, int threads, const NetHost& host, std::string& problem) {
        auto r = openFake(path, way, threads, host, problem);
        Fake once;
        once.fail_at = 5;
        return way == kNpu && tries++ == 0 ? std::make_unique<FakeRunner>(way, once) : std::move(r);
    });
    const auto all = NetTrial::run(kSmall, 1, 0.05f, false);
    CHECK(tries == 2 && chosen(all) == "NPU");
}

void testCrash() {
    Fake crash;
    crash.abort_at_open = true;
    phone({{"NPU", crash}});
    int end = trialElsewhere();
    CHECK(WIFSIGNALED(end) && WTERMSIG(end) == SIGABRT);
    const auto all = NetTrial::run(kSmall, 1, 0.05f, false);      // would end this test if it tried again
    CHECK(opened[number(kNpu)] == 0);
    CHECK(result(all, "NPU") && result(all, "NPU")->problem == "crashed");
    CHECK(chosen(all) == "NPU int8");
    CHECK(result(all, "GPU") && result(all, "CPU"));

    // Crash at the first pass, also when a drive opens the network without a trial before.
    crash = {};
    crash.abort_at = 0;
    phone({{"GPU", crash}});
    end = trialElsewhere();
    CHECK(WIFSIGNALED(end));
    CHECK(chosen(NetTrial::run(kSmall, 1, 0.05f, false)) == "NPU" && opened[number(kGpu)] == 0);

    // Crash in the middle of the measurement: the other chips still get their turn.
    crash = {};
    crash.abort_at = 7;
    phone({{"NPU", crash}});
    CHECK(WTERMSIG(trialElsewhere()) == SIGABRT);
    const auto later = NetTrial::run(kSmall, 1, 0.05f, false);
    CHECK(result(later, "NPU") && result(later, "NPU")->problem == "crashed" && chosen(later) == "NPU int8" && result(later, "GPU"));

    // Closed from outside, for example by the driver who only had a quick look: some more chances, then never again.
    crash = {};
    crash.kill_at_open = true;
    phone({{"GPU", crash}});
    for (int i = 0; i < 3; ++i) CHECK(WTERMSIG(trialElsewhere()) == SIGKILL);
    CHECK(trialElsewhere() == 0);
    CHECK(result(NetTrial::run(kSmall, 1, 0.05f, false), "GPU")->problem == "crashed");
}

/// A drive in a process of its own that ends with `end`. Returns the signal, 0 if it ended well.
int driveElsewhere(const std::function<void(Net&)>& end) {
    const pid_t child = fork();
    if (child == 0) {
        Net net;
        if (!net.open(kSmall, 1) || !waitFor(net, Chip::NPU)) _exit(9);
        end(net);
        net = Net();
        _exit(0);
    }
    int status = 0;
    waitpid(child, &status, 0);
    return WIFSIGNALED(status) ? WTERMSIG(status) : WEXITSTATUS(status);
}

/// A driver that takes the app with it in the middle of a drive must not do so in every drive.
void testCrashInDrive() {
    const auto passes = [](Net& net) { for (int i = 0; i < 80; ++i) net.run(); };
    const auto elsewhere = [](Net&) { std::abort(); };
    const auto best = [] { return chosen(NetTrial::results(kSmall)); };
    phone({});
    CHECK(trialElsewhere() == 0 && best() == "NPU");
    CHECK(driveElsewhere(passes) == 0 && best() == "NPU");
    CHECK(driveElsewhere([](Net&) { raise(SIGKILL); }) == SIGKILL && best() == "NPU");      // closed by the driver
    CHECK(driveElsewhere([](Net&) { raise(SIGKILL); }) == SIGKILL && best() == "NPU");
    fakes["NPU"].abort_at = 40;
    CHECK(driveElsewhere(passes) == SIGABRT && best() == "GPU");
    CHECK(result(NetTrial::results(kSmall), "NPU")->problem == "crashed");

    // On another thread the reason is not sure: the chip loses its place when it happens in two drives in a row.
    phone({});
    CHECK(trialElsewhere() == 0);
    CHECK(driveElsewhere(elsewhere) == SIGABRT && best() == "NPU");
    CHECK(driveElsewhere(passes) == 0);
    CHECK(driveElsewhere(elsewhere) == SIGABRT && best() == "NPU");
    CHECK(driveElsewhere(elsewhere) == SIGABRT && best() == "GPU");
}

/// One chip that hangs while it prepares itself does not hold up the other one.
void testHangAtOpen() {
    Fake hangs;
    hangs.hang_at_open = true;
    const NetHost host = phone({{"NPU", hangs}});
    std::thread([host] { std::string why; openRunner(kSmall, kNpu, 1, host, why); }).detach();
    while (opened[number(kNpu)] == 0) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    const auto begin = std::chrono::steady_clock::now();
    std::string why;
    CHECK(openRunner(kSmall, kGpu, 1, host, why) && seconds(begin) < 5);
}

/// A network that is still being prepared elsewhere: wait for it, and do not remember it as an error.
void testBusy() {
    const NetHost host = phone({});
    NetTrial::run(kSmall, 1, 0.05f, false);
    auto other = std::make_unique<NetGuard>(NetState(kSmall, host).guardFile(kNpu));
    Net net;
    CHECK(other->standing() && net.open(kSmall, 1));
    for (int i = 0; i < 10; ++i) CHECK(net.run() && net.chip() == Chip::CPU);
    other.reset();
    CHECK(waitFor(net, Chip::NPU));

    phone({});
    replaceRunner([](const std::string& path, Way way, int threads, const NetHost& h, std::string& problem) {
        if (way == kNpu) { problem = kBusy; return std::unique_ptr<Runner>(); }
        return openFake(path, way, threads, h, problem);
    });
    CHECK(!result(NetTrial::run(kSmall, 1, 0.05f, false), "NPU") && NetTrial::needed(kSmall));
    replaceRunner(openFake);
    CHECK(chosen(NetTrial::run(kSmall, 1, 0.05f, false)) == "NPU" && !NetTrial::needed(kSmall));
}

void testDrive() {
    // An error in the middle: the same picture is answered by the CPU, the GPU follows.
    Fake f{2};
    f.fail_at = 60;
    phone({{"NPU", f}});
    NetTrial::run(kSmall, 1, 0.05f, false);
    Net net;
    CHECK(net.open(kSmall, 1) && waitFor(net, Chip::NPU));
    bool good = true, right = true;
    for (int i = 0; i < 80; ++i) {
        std::fill(net.in(0), net.in(0) + 72, static_cast<float>(i));
        good = net.run() && good;
        right = right && std::fabs(net.out(0)[2] - static_cast<float>(i)) < 0.01f;
    }
    CHECK(good && right);
    CHECK(waitFor(net, Chip::GPU));

    // A driver that hangs costs less than a second.
    f = {2};
    f.hang_at = 60;
    phone({{"NPU", f}, {"NPU int8", {1, true}}, {"GPU", {1, true}}});
    NetTrial::run(kSmall, 1, 0.05f, false);
    CHECK(net.open(kSmall, 1) && waitFor(net, Chip::NPU));
    float longest = 0;
    for (int i = 0; i < 80; ++i) {
        const auto begin = std::chrono::steady_clock::now();
        CHECK(net.run());
        longest = std::max(longest, seconds(begin));
    }
    CHECK(longest > 0.3f && longest < 1.0f && net.chip() == Chip::CPU);

    // Numbers that are none: 16 bits on a chip can overflow with some pictures. Such an answer never gets out.
    f = {2};
    f.nan_at = 60;
    phone({{"NPU", f}, {"NPU int8", {1, true}}, {"GPU", {1, true}}});
    NetTrial::run(kSmall, 1, 0.05f, false);
    CHECK(net.open(kSmall, 1) && waitFor(net, Chip::NPU));
    for (int i = 0; i < 80; ++i) CHECK(net.run() && std::isfinite(net.out(1)[0]));
    CHECK(net.chip() == Chip::CPU);

    // The chip fails in a moment without memory for the CPU: some pictures are lost, not the rest of the drive.
    static std::atomic<int> refused;
    f = {2};
    f.fail_at = 40;
    phone({{"NPU", f}, {"NPU int8", {1, true}}, {"GPU", {1, true}}});
    NetTrial::run(kSmall, 1, 0.05f, false);
    CHECK(net.open(kSmall, 1) && waitFor(net, Chip::NPU));
    replaceRunner([](const std::string& path, Way way, int threads, const NetHost& h, std::string& problem) {
        return way.chip == Chip::CPU && refused++ < 6 ? nullptr : openFake(path, way, threads, h, problem);
    });
    int lost = 0;
    for (int i = 0; i < 80; ++i) if (!net.run()) ++lost;
    CHECK(refused > 6 && lost > 0 && lost < 6 && net.run());

    // Heat: the GPU becomes slower than the CPU.
    f = {8};
    f.slow_from = 40;
    phone({{"NPU", {1, true}}, {"NPU int8", {1, true}}, {"GPU", f}});
    NetTrial::run(kSmall, 1, 0.05f, false);
    CHECK(net.open(kSmall, 1) && waitFor(net, Chip::GPU));
    CHECK(waitFor(net, Chip::CPU, 200));
    CHECK(net.milliseconds() < 80);

    // Nothing works, not even the CPU: an error, no crash.
    f = {};
    f.fail_at = 0;
    phone({{"CPU", f}, {"CPU int8", f}});
    CHECK(net.open(kSmall, 1) && !net.run());
    phone({{"CPU", {1, true}}, {"CPU int8", {1, true}}});
    CHECK(!net.open(kSmall, 1));
}

void testState() {
    CHECK(netFile("a.b/x.tflite", true) == "a.b/x.int8.tflite" && netFile("x.tflite", false) == "x.tflite");
    CHECK(readyFile("a.b/x.tflite", false, "SM8750") == "a.b/x.SM8750.tflite");
    CHECK(readyFile("x.tflite", true, "SM8750-AC") == "x.int8.SM8750.tflite");
    CHECK(readyFile("x.tflite", false, "").empty());
    // LiteRT takes the first NPU library of a folder. It must be the one of the maker of this phone.
    CHECK(npuMaker("QTI qcom") == "Qualcomm" && npuMaker(" qcom") == "Qualcomm" && npuMaker("Mediatek mt6989") == "MediaTek");
    CHECK(npuMaker("Samsung s5e9945").empty() && npuMaker("Google zuma").empty() && npuMaker(" ").empty() && npuMaker("mtk").empty());
    const NetHost shop{folder(), folder(), "b"};
    for (const char* maker : {"MediaTek", "Qualcomm"}) for (const char* part : {"Dispatch", "CompilerPlugin"})
        std::ofstream(shop.library_dir + "/libLiteRt" + part + "_" + maker + ".so") << maker;
    const auto text = [](const std::string& file) { std::string t; std::ifstream(file) >> t; return t; };
    for (const char* maker : {"Qualcomm", "MediaTek", "Qualcomm"}) {
        const std::string drivers = npuFolder(shop, maker);
        const std::string dispatch = drivers + "/libLiteRtDispatch_", plugin = drivers + "/libLiteRtCompilerPlugin_";
        CHECK(!drivers.empty() && text(dispatch + maker + ".so") == maker && text(plugin + maker + ".so") == maker);
        const char* other = maker[0] == 'Q' ? "MediaTek" : "Qualcomm";
        CHECK(access((dispatch + other + ".so").c_str(), F_OK) != 0 && access((plugin + other + ".so").c_str(), F_OK) != 0);
    }
    const NetHost updated{folder(), shop.state_dir, "c"};                  // every update puts the libraries into another folder
    std::ofstream(updated.library_dir + "/libLiteRtDispatch_Qualcomm.so") << "new";
    CHECK(text(npuFolder(updated, "Qualcomm") + "/libLiteRtDispatch_Qualcomm.so") == "new");
    CHECK(npuFolder({"/lib", "/proc/none", "b"}, "Qualcomm").empty());

    const NetHost host = phone({});
    const NetState state(kSmall, host);
    state.save({{kGpu, 100, 20, 5, 0.5f, ""}, {kNpu, 1, 2, 0, 0, "text with\nline break"}});
    const auto back = state.load();
    CHECK(back.size() == 2 && back[0].way == kGpu && back[1].problem == "text with line break");
    NEAR(back[0].ms, 5, 0.01);
    NEAR(back[0].error, 0.5, 0.001);

    // Damaged file: whatever is readable, never a crash.
    const std::string file = host.state_dir + "/small.tflite.ways";
    std::ifstream in(file);
    std::string first;
    std::getline(in, first);
    for (const char* rest : {"\n9 9 9 9 9 9 x\n", "\n1 0 nan nan nan nan\n", "\n1 0 3\n", "\n\n\n", ""}) {
        std::ofstream(file) << first << rest;
        CHECK(state.load().empty());
    }
    std::ofstream(file) << std::string(200000, '7');
    CHECK(state.load().empty());

    // A folder that cannot be written: the CPU works, nothing is remembered.
    setNetHost({"/lib", "/proc/none", "b"});
    CHECK(chosen(NetTrial::run(kSmall, 1, 0.05f, false)).rfind("CPU", 0) == 0);
    CHECK(!NetTrial::needed(kSmall));                             // or it would begin again every time the app is opened
    Net net;
    CHECK(net.open(kSmall, 1) && net.run());
}

void testRace() {
    // The NPU leaves the GPU to the display: it wins if it is not much slower.
    const auto best = [](float gpu, float npu, float npu8, float cpu, float cpu8) {
        const std::vector<Known> k{{kCpu, 0, 0, cpu, 0, ""}, {kGpu, 0, 0, gpu, 0, ""}, {kNpu, 0, 0, npu, 0, ""},
                                   {kNpu8, 0, 0, npu8, 0, ""}, {kCpu8, 0, 0, cpu8, 0, ""}};
        return bestWay(k)->way;
    };
    CHECK(best(20, 24, 24, 90, 90) == kNpu && best(20, 28, 28, 90, 90) == kGpu && best(50, 60, 60, 30, 28) == kCpu);
    // 8 bits must be clearly faster, and what is quick enough stays exact.
    CHECK(best(90, 20, 14, 90, 90) == kNpu && best(90, 20, 12, 90, 90) == kNpu8);
    CHECK(best(90, 7, 1, 90, 90) == kNpu && best(90, 90, 90, 60, 30) == kCpu8);
    // What is quick on the CPU stays there.
    CHECK(best(1, 1, 1, 2, 2) == kCpu && best(1, 1, 1, 9, 9) == kNpu);
    CHECK(bestWay({}) == nullptr && bestWay({{kGpu, 0, 0, 5, 0, "crashed"}}) == nullptr);
}

void testTolerance() {
    Runner* maps = new FakeRunner(kGpu, {});
    const std::unique_ptr<Runner> hold(maps);
    const std::vector<std::vector<float>> cpu{{100, 0, -100}, {0.0f}};
    CHECK(answerError(*maps, cpu, cpu) == 0);
    CHECK(answerError(*maps, {{101, 0, -99}, {0.001f}}, cpu) < 1);
    CHECK(answerError(*maps, {{-100, 0, 100}, {0.0f}}, cpu) > 10);
    CHECK(answerError(*maps, {{100, 0, -100}, {0.1f}}, cpu) > 1);         // a small map counts as much as a large one
    CHECK(answerError(*maps, {{100, 0, -100}, {INFINITY}}, cpu) > 1);
    maps->steps = {1.0f, 1.0f / 256};                                      // 8 bits: chips round in other places
    CHECK(answerError(*maps, {{110, 5, -92}, {0.004f}}, cpu) < 1);
    CHECK(answerError(*maps, {{50, 0, -50}, {0.0f}}, cpu) > 1);
    CHECK(answerError(*maps, {{100, 0, -100}, {0.02f}}, cpu) > 1);
}

} // namespace

int main() {
    testRealNetwork();
    testBrokenFiles();
    testCrash();                              // before the first thread is started: it forks
    testCrashInDrive();
    testChoice();
    testRefusals();
    testTogether();
    testSecondChance();
    testBusy();
    testDrive();
    testState();
    testRace();
    testTolerance();
    testHangAtOpen();                         // last: its NPU stays blocked
    const int bad = REPORT();
    std::fflush(stdout);
    std::_Exit(bad);                          // without waiting for the driver that hangs
}
