/// @file net_report.cpp  What a phone tells about its drivers, for finding a fault from a distance.
#include "net_runner.hpp"
#include "miles/log.hpp"
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <dirent.h>
#include <dlfcn.h>
#include <fstream>
#include <iterator>
#include <map>
#include <sys/stat.h>
#include <sys/utsname.h>
#if defined(__aarch64__)
#include <sys/auxv.h>
#endif
#if defined(__ANDROID__)
#include <sys/system_properties.h>
#endif

namespace miles {
namespace {

std::string property(const char* name) {
#if defined(__ANDROID__)
    char value[PROP_VALUE_MAX] = {};
    __system_property_get(name, value);
    return value;
#else
    (void)name;
    return {};
#endif
}

/// Every line also goes to the log at once: if a driver ends the process, the lines so far are not lost.
class Lines {
public:
    void add(const std::string& line) {
        logInfo("net: %s", line.c_str());
        all.push_back(line);
    }
    std::vector<std::string> all;
};

std::string ofPhone(const char* folder_or_file) { return std::string("/sys/devices/system/cpu/") + folder_or_file; }

/// "2 x 4473 MHz, 6 x 3532 MHz", and what the cores can do.
std::string cores() {
    std::map<int, int, std::greater<>> speeds;
    for (int i = 0; i < 32; ++i) {
        const std::string core = ofPhone("cpu") + std::to_string(i);
        if (struct stat s {}; stat(core.c_str(), &s) != 0) break;
        long khz = 0;
        std::ifstream(core + "/cpufreq/cpuinfo_max_freq") >> khz;
        ++speeds[static_cast<int>(khz / 1000)];
    }
    std::string text;
    for (const auto& [mhz, count] : speeds)
        text += (text.empty() ? "" : ", ") + std::to_string(count) + " x " + (mhz > 0 ? std::to_string(mhz) + " MHz" : "unknown speed");
#if defined(__aarch64__)
    // Bits of the kernel: HWCAP_ASIMDHP, HWCAP_ASIMDDP, HWCAP_SVE, HWCAP2_I8MM, HWCAP2_SME.
    const unsigned long one = getauxval(AT_HWCAP), two = getauxval(AT_HWCAP2);
    text += "; can";
    if (one & (1ul << 10)) text += " fp16";
    if (one & (1ul << 20)) text += " dotprod";
    if (one & (1ul << 22)) text += " sve";
    if (two & (1ul << 13)) text += " i8mm";
    if (two & (1ul << 23)) text += " sme";
#endif
    return text;
}

/// "2.53.0.261127142438": the number that Qualcomm writes into its library.
std::string buildOf(const std::string& file) {
    std::ifstream in(file, std::ios::binary);
    const std::string bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    for (size_t at = bytes.find("v2."); at != std::string::npos; at = bytes.find("v2.", at + 1)) {
        size_t end = at + 1;
        while (end < bytes.size() && (std::isdigit(static_cast<unsigned char>(bytes[end])) || bytes[end] == '.')) ++end;
        const std::string number = bytes.substr(at + 1, end - at - 1);
        if (std::count(number.begin(), number.end(), '.') == 3 && number.size() > 12) return number;
    }
    return {};
}

/// The beginning of QnnInterface_t, as Qualcomm describes it.
struct QnnProvider {
    uint32_t    backend;
    const char* name;
    uint32_t    core[3], own[3];
};

std::string version(const uint32_t* v) { return std::to_string(v[0]) + "." + std::to_string(v[1]) + "." + std::to_string(v[2]); }

template <typename F>
F function(void* library, const char* name) { return reinterpret_cast<F>(dlsym(library, name)); }

void describeQnn(void* library, Lines& lines) {
    const auto providers = function<uint64_t (*)(const QnnProvider***, uint32_t*)>(library, "QnnInterface_getProviders");
    const QnnProvider** list = nullptr;
    uint32_t count = 0;
    if (!providers || providers(&list, &count) != 0 || !list) return;
    for (uint32_t i = 0; i < count; ++i)
        if (list[i]) lines.add("QNN: " + std::string(list[i]->name ? list[i]->name : "?") + ", interface " + version(list[i]->core) +
                               ", backend " + version(list[i]->own));
}

/// Numbers from the header of OpenCL (CL_DEVICE_TYPE_GPU, CL_DEVICE_NAME, CL_DRIVER_VERSION, CL_DEVICE_VERSION).
void describeOpenCl(void* library, Lines& lines) {
    constexpr uint64_t kGpu = 1 << 2;
    constexpr uint32_t kName = 0x102B, kDriver = 0x102D, kVersion = 0x102F;
    const auto platforms = function<int32_t (*)(uint32_t, void**, uint32_t*)>(library, "clGetPlatformIDs");
    const auto devices = function<int32_t (*)(void*, uint64_t, uint32_t, void**, uint32_t*)>(library, "clGetDeviceIDs");
    const auto info = function<int32_t (*)(void*, uint32_t, size_t, void*, size_t*)>(library, "clGetDeviceInfo");
    void *platform = nullptr, *device = nullptr;
    uint32_t count = 0;
    if (!platforms || !devices || !info) { lines.add("OpenCL: the library has no functions"); return; }
    if (const int32_t e = platforms(1, &platform, &count); e != 0 || count == 0) { lines.add("OpenCL: no platform, error " + std::to_string(e)); return; }
    if (const int32_t e = devices(platform, kGpu, 1, &device, &count); e != 0 || count == 0) { lines.add("OpenCL: no GPU, error " + std::to_string(e)); return; }
    const auto text = [&](uint32_t what) {
        char value[256] = {};
        return info(device, what, sizeof value - 1, value, nullptr) == 0 ? std::string(value) : "?";
    };
    lines.add("OpenCL: " + text(kName) + ", " + text(kVersion) + ", driver " + text(kDriver));
}

/// Null if it does not load; the line then has the words of the system. What is loaded stays loaded.
void* load(const std::string& name, const std::string& folder, Lines& lines) {
    const std::string file = folder.empty() ? name : folder + "/" + name;
    logInfo("net: loading %s", file.c_str());
    void* library = dlopen(file.c_str(), RTLD_NOW | RTLD_LOCAL);
    const char* why = library ? nullptr : dlerror();
    lines.add("load " + name + (folder.empty() ? " (of the phone): " : ": ") + (library ? "ok" : why ? why : "refused"));
    return library;
}

} // namespace

ChipNames chipNames() {
    return {property("ro.soc.manufacturer"), property("ro.soc.model"), property("ro.hardware"), property("ro.board.platform")};
}

std::string npuMaker(const ChipNames& names) { return npuMaker(names.maker + " " + names.hardware); }

void* loadedFunction(const char* library, const char* name) {
    void* handle = dlopen(library, RTLD_NOW | RTLD_NOLOAD);
    if (!handle) return nullptr;
    void* found = dlsym(handle, name);
    dlclose(handle);                                   // whoever loaded it keeps it
    return found;
}

std::vector<std::string> NetTrial::drivers() { return describeDrivers(netHost(), chipNames()); }

std::vector<std::string> describeDrivers(const NetHost& host, const ChipNames& names) {
    const std::string maker = npuMaker(names);
    Lines lines;
    lines.add("chip: maker \"" + names.maker + "\", model \"" + names.model + "\", hardware \"" + names.hardware +
              "\", platform \"" + names.platform + "\"");
    lines.add("processor: " + cores());
    if (utsname u {}; uname(&u) == 0) lines.add("kernel: " + std::string(u.release) + " " + u.machine);

    // The part for the NPU itself ("Skel") is not for this processor: it can only be looked for.
    std::vector<std::string> stubs;
    int found = 0;
    lines.add("library folder: " + host.library_dir);
    if (DIR* folder = opendir(host.library_dir.c_str())) {
        std::vector<std::string> files;
        while (const dirent* f = readdir(folder)) files.emplace_back(f->d_name);
        closedir(folder);
        std::sort(files.begin(), files.end());
        for (const std::string& name : files) {
            if (name.find("LiteRt") == std::string::npos && name.find("Qnn") == std::string::npos && name.find("euron") == std::string::npos) continue;
            struct stat s {};
            stat((host.library_dir + "/" + name).c_str(), &s);
            lines.add("  " + name + " " + std::to_string(s.st_size) + " bytes");
            ++found;
            if (name.find("Stub") != std::string::npos) stubs.push_back(name);
        }
    }
    if (found == 0) lines.add("  no libraries here: they are still packed in the app, or the folder is wrong");

    lines.add("maker of the NPU: " + (maker.empty() ? std::string("none that the app has libraries for") : maker));
    load("libLiteRt.so", host.library_dir, lines);
    const char* runtime = nullptr;
    const auto ask = reinterpret_cast<int (*)(const char**)>(loadedFunction("libLiteRt.so", "LiteRtGetRuntimeAbiVersion"));
    if (ask && ask(&runtime) == 0 && runtime) lines.add("LiteRT: binary interface " + std::string(runtime));
    if (!maker.empty() && !host.state_dir.empty()) {
        const std::string folder = npuFolder(host, maker);
        lines.add("folder for LiteRT: " + (folder.empty() ? std::string("cannot be written") : folder));
        load("libLiteRtDispatch_" + maker + ".so", folder, lines);
        load("libLiteRtCompilerPlugin_" + maker + ".so", folder, lines);
    }
    if (maker == "Qualcomm") {
        load("libcdsprpc.so", "", lines);
        load("libQnnSystem.so", host.library_dir, lines);
        if (void* htp = load("libQnnHtp.so", host.library_dir, lines)) describeQnn(htp, lines);
        const std::string build = buildOf(host.library_dir + "/libQnnHtp.so");
        if (!build.empty()) lines.add("QNN: build " + build);
        load("libQnnHtpPrepare.so", host.library_dir, lines);
        for (const std::string& stub : stubs) load(stub, host.library_dir, lines);
    } else if (maker == "MediaTek") {
        for (const char* name : {"libneuronusdk_adapter.mtk.so", "libneuronusdk_adapter.9.mtk.so", "libneuron_adapter_mgvi.so", "libneuron_sys_util.mtk.so"}) load(name, "", lines);
    }
    load("libLiteRtClGlAccelerator.so", host.library_dir, lines);
    for (const char* name : {"libOpenCL.so", "libOpenCL-pixel.so", "libGLES_mali.so"})
        if (void* cl = load(name, "", lines)) { describeOpenCl(cl, lines); break; }
    return lines.all;
}

} // namespace miles
