#ifndef ADAS_APP_APPLICATION_HPP
#define ADAS_APP_APPLICATION_HPP

/**
 * @file Application.hpp
 * @brief Window, keyboard, main loop: puts the Simulation on screen.
 */

#include "app/Simulation.hpp"
#include "core/Logger.hpp"
#include "swc/RenderingSWC.hpp"

#include <memory>
#include <string>

struct GLFWwindow;

namespace adas {

constexpr int kMinWindowWidth  = 640;    ///< Smaller windows have no room for the instruments [px]
constexpr int kMinWindowHeight = 480;

struct AppOptions {
    int         scenario = 0;          ///< Index of the first scenario, 0-based
    bool        hold     = false;      ///< Stay on the scenario instead of cycling
    uint32      seed     = 1;
    int         width    = 1280;
    int         height   = 720;
    render::CameraMode camera = render::CameraMode::CHASE;

    std::string screenshot;            ///< Write one PNG and exit, instead of running
    float32     screenshot_at = 10.0f; ///< Simulated seconds into the scenario
};

class Application {
public:
    explicit Application(AppOptions options);
    ~Application();
    Application(const Application&) = delete;
    Application& operator=(const Application&) = delete;

    bool init();

    /// Blocks until the window is closed (or the screenshot is written).
    /// @return false if the requested screenshot could not be written.
    bool run();

    void shutdown();   ///< Idempotent

private:
    bool createWindow();
    void runInteractive();
    bool writeScreenshot();
    void onKey(int key);

    static void glfwErrorCallback(int error, const char* description);
    static void glfwKeyCallback(GLFWwindow* window, int key, int scancode, int action, int mods);

    AppOptions  options_;
    Logger      log_{"Application"};
    GLFWwindow* window_ = nullptr;
    Simulation  simulation_;
    std::unique_ptr<RenderingSWC> rendering_;
};

} // namespace adas

#endif // ADAS_APP_APPLICATION_HPP
