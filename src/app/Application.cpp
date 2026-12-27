#include "app/Application.hpp"

#include <GL/glew.h>
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#include "stb/stb_image_write.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

namespace adas {

Application::Application(AppOptions options)
    : options_(std::move(options)) {}

Application::~Application() { shutdown(); }

// ═══════════════════════════════════════════════════════════════════════════
//  Start-up / Shutdown
// ═══════════════════════════════════════════════════════════════════════════

bool Application::init() {
    if (!createWindow()) {
        log_.fatal("Cannot open an OpenGL 3.3 window");
        return false;
    }

    auto& scenario = simulation_.scenario();
    scenario.setSeed(options_.seed);
    if (!simulation_.init()) return false;
    // Also if it is the first one that was asked for: the same run as in test_closed_loop
    if (options_.hold || options_.scenario != 0) scenario.setScenario(options_.scenario);
    if (options_.hold) scenario.setAutoCycle(false);

    rendering_ = std::make_unique<RenderingSWC>(window_);
    rendering_->setCamera(options_.camera);
    if (!rendering_->init()) return false;

    auto& bus = simulation_.bus();
    bool ok = true;
    ok &= bus.connectReceiver(signal::SCENARIO_CONFIG, rendering_->port_scenario_config);
    ok &= bus.connectReceiver(signal::EGO_STATE,       rendering_->port_ego_state);
    ok &= bus.connectReceiver(signal::ROAD_GEOMETRY,   rendering_->port_road_geometry);
    ok &= bus.connectReceiver(signal::ROAD_FEATURES,   rendering_->port_road_features);
    ok &= bus.connectReceiver(signal::OBJECT_LIST,     rendering_->port_object_list);
    ok &= bus.connectReceiver(signal::BEST_TRAJECTORY, rendering_->port_best_trajectory);
    ok &= bus.connectReceiver(signal::HUD_STATE,       rendering_->port_hud_state);
    if (!ok || !rendering_->configure()) return false;

    log_.info("Keys: N/P or arrows = scenario, 1-8 = pick one, Space = auto-cycle, "
              "R = restart, C = camera, Esc = quit");
    return true;
}

bool Application::createWindow() {
    glfwSetErrorCallback(glfwErrorCallback);
    if (!glfwInit()) return false;

    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
    glfwWindowHint(GLFW_SAMPLES, 4);
    glfwWindowHint(GLFW_VISIBLE, options_.screenshot.empty() ? GLFW_TRUE : GLFW_FALSE);

    window_ = glfwCreateWindow(options_.width, options_.height, "ADAS-Miles", nullptr, nullptr);
    if (!window_) return false;

    glfwSetWindowSizeLimits(window_, kMinWindowWidth, kMinWindowHeight, GLFW_DONT_CARE, GLFW_DONT_CARE);

    glfwMakeContextCurrent(window_);
    glfwSwapInterval(1);
    glfwSetWindowUserPointer(window_, this);
    glfwSetKeyCallback(window_, glfwKeyCallback);

    glewExperimental = GL_TRUE;
    const GLenum status = glewInit();
    // GLEW built for GLX reports this under Wayland although all entry points loaded.
    if (status != GLEW_OK && status != GLEW_ERROR_NO_GLX_DISPLAY) return false;
    glGetError();   // glewInit leaves a harmless GL_INVALID_ENUM behind on core profiles
    return true;
}

void Application::shutdown() {
    // GL objects have to go while the context still exists.
    if (rendering_) {
        if (rendering_->state() != ComponentState::SHUTDOWN) rendering_->shutdown();
        rendering_.reset();
    }
    simulation_.shutdown();
    if (window_) {
        glfwDestroyWindow(window_);
        window_ = nullptr;
    }
    glfwTerminate();
}

// ═══════════════════════════════════════════════════════════════════════════
//  Main Loop
// ═══════════════════════════════════════════════════════════════════════════

bool Application::run() {
    if (!options_.screenshot.empty()) return writeScreenshot();
    runInteractive();
    return true;
}

void Application::runInteractive() {
    using Clock = std::chrono::steady_clock;
    constexpr double kMaxFrame = 0.1;     // after a stall, slow down instead of catching up
    constexpr double kMinFrame = 0.002;   // don't spin when vsync is unavailable

    auto   previous    = Clock::now();
    double accumulated = Simulation::kStep;   // guarantees one step before the first image

    while (!glfwWindowShouldClose(window_)) {
        glfwPollEvents();

        const auto   now   = Clock::now();
        const double frame = std::min(std::chrono::duration<double>(now - previous).count(), kMaxFrame);
        previous = now;

        accumulated += frame;
        while (accumulated >= Simulation::kStep) {
            simulation_.step();
            accumulated -= Simulation::kStep;
        }

        rendering_->setExtrapolation(static_cast<float32>(accumulated));
        rendering_->step(static_cast<float>(frame));
        glfwSwapBuffers(window_);

        const std::chrono::duration<double> spent = Clock::now() - now;
        if (spent.count() < kMinFrame) {
            std::this_thread::sleep_for(std::chrono::duration<double>(kMinFrame - spent.count()));
        }
    }
}

bool Application::writeScreenshot() {
    // Only the last images are drawn: enough for camera and HUD smoothing to settle. Early
    // in a run the last one is repeated instead, until the fade from black is over as well.
    constexpr int kWarmUpImages = 60;
    const int steps = std::max(1, static_cast<int>(std::lround(options_.screenshot_at / Simulation::kStep)));

    rendering_->setExtrapolation(0.0f);
    for (int i = 0; i < steps; ++i) {
        simulation_.step();
        if (steps - i <= kWarmUpImages) rendering_->step(Simulation::kStep);
    }
    for (int i = steps; i < kWarmUpImages; ++i) rendering_->step(Simulation::kStep);
    glFinish();

    int w = 0, h = 0;
    glfwGetFramebufferSize(window_, &w, &h);
    std::vector<unsigned char> pixels(static_cast<size_t>(w) * static_cast<size_t>(h) * 3);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadBuffer(GL_BACK);
    glReadPixels(0, 0, w, h, GL_RGB, GL_UNSIGNED_BYTE, pixels.data());

    // Not stbi_write_png(): it does not notice when the disk is full.
    const std::string& path = options_.screenshot;
    std::ofstream file(path, std::ios::binary);
    const bool    opened = file.is_open();
    const auto append = [](void* out, void* data, int size) {
        static_cast<std::ofstream*>(out)->write(static_cast<const char*>(data), size);
    };
    stbi_flip_vertically_on_write(1);
    const bool encoded = opened && stbi_write_png_to_func(append, &file, w, h, 3, pixels.data(), w * 3);
    file.close();
    if (!encoded || !file) {
        log_.error("Cannot write " + path);
        std::error_code ignored;
        if (opened && std::filesystem::is_regular_file(path, ignored)) std::filesystem::remove(path, ignored);
        return false;
    }
    log_.info("Wrote " + path);
    return true;
}

// ═══════════════════════════════════════════════════════════════════════════
//  Input
// ═══════════════════════════════════════════════════════════════════════════

void Application::onKey(int key) {
    auto& scenario = simulation_.scenario();
    switch (key) {
        case GLFW_KEY_ESCAPE: glfwSetWindowShouldClose(window_, GLFW_TRUE); break;
        case GLFW_KEY_RIGHT:
        case GLFW_KEY_N:      scenario.nextScenario(); break;
        case GLFW_KEY_LEFT:
        case GLFW_KEY_P:      scenario.prevScenario(); break;
        case GLFW_KEY_R:      scenario.restartScenario(); break;
        case GLFW_KEY_SPACE:  scenario.setAutoCycle(!scenario.autoCycle()); break;
        case GLFW_KEY_C:      rendering_->cycleCamera(); break;
        default:
            if (key >= GLFW_KEY_1 && key <= GLFW_KEY_8) scenario.setScenario(key - GLFW_KEY_1);
            break;
    }
}

void Application::glfwKeyCallback(GLFWwindow* window, int key, int /*scancode*/, int action, int /*mods*/) {
    auto* app = static_cast<Application*>(glfwGetWindowUserPointer(window));
    if (app && app->rendering_ && action == GLFW_PRESS) app->onKey(key);
}

void Application::glfwErrorCallback(int /*error*/, const char* description) {
    Logger("GLFW").error(description);
}

} // namespace adas
