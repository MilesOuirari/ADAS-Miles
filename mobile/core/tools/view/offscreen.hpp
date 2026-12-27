#ifndef MILES_TOOLS_VIEW_OFFSCREEN_HPP
#define MILES_TOOLS_VIEW_OFFSCREEN_HPP

/**
 * @file offscreen.hpp
 * @brief OpenGL ES 3.0 without a window, for pictures and tests on the desktop.
 */

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>

#include <cstdint>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace miles::view {

/// Upright picture, 3 bytes per pixel.
struct Shot {
    int width = 0, height = 0;
    std::vector<uint8_t> rgb;
    const uint8_t* at(int x, int y) const { return &rgb[3 * (static_cast<size_t>(y) * static_cast<size_t>(width) + static_cast<size_t>(x))]; }
};

class Offscreen {
public:
    Offscreen() {
        const auto platform = reinterpret_cast<PFNEGLGETPLATFORMDISPLAYEXTPROC>(eglGetProcAddress("eglGetPlatformDisplayEXT"));
        if (platform) display_ = platform(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, nullptr);
        if (display_ == EGL_NO_DISPLAY) display_ = eglGetDisplay(EGL_DEFAULT_DISPLAY);
        if (!eglInitialize(display_, nullptr, nullptr)) return;
        eglBindAPI(EGL_OPENGL_ES_API);
        const EGLint wanted[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
                                 EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_DEPTH_SIZE, 24, EGL_NONE};
        EGLint n = 0;
        if (!eglChooseConfig(display_, wanted, &config_, 1, &n) || n < 1) return;
        createContext();
    }
    ~Offscreen() {
        destroyContext();
        if (display_ != EGL_NO_DISPLAY) eglTerminate(display_);
    }
    Offscreen(const Offscreen&) = delete;
    Offscreen& operator=(const Offscreen&) = delete;

    bool ok() const { return context_ != EGL_NO_CONTEXT; }

    /// What Android does when the app comes back: every GL object is gone.
    void loseContext() { destroyContext(); createContext(); }

    /// Makes a picture of this size the target. `samples` 0 = like a window without smoothing.
    void resize(int width, int height, int samples = 0) {
        if (width == width_ && height == height_ && samples == samples_) return;
        release();
        width_ = width; height_ = height; samples_ = samples;
        glGenFramebuffers(1, &target_);
        glGenRenderbuffers(1, &color_);
        glGenRenderbuffers(1, &depth_);
        glBindRenderbuffer(GL_RENDERBUFFER, color_);
        glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_RGBA8, width, height);
        glBindRenderbuffer(GL_RENDERBUFFER, depth_);
        glRenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_DEPTH_COMPONENT24, width, height);
        glBindRenderbuffer(GL_RENDERBUFFER, 0);
        glBindFramebuffer(GL_FRAMEBUFFER, target_);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, color_);
        glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depth_);
    }
    void bind() const { glBindFramebuffer(GL_FRAMEBUFFER, target_); }

    Shot read() {
        Shot s;
        s.width = width_; s.height = height_;
        std::vector<uint8_t> raw(static_cast<size_t>(width_) * static_cast<size_t>(height_) * 4);
        GLuint plain = 0, color = 0;
        if (samples_ > 0) {
            glGenFramebuffers(1, &plain);
            glGenRenderbuffers(1, &color);
            glBindRenderbuffer(GL_RENDERBUFFER, color);
            glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, width_, height_);
            glBindRenderbuffer(GL_RENDERBUFFER, 0);
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, plain);
            glFramebufferRenderbuffer(GL_DRAW_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, color);
            glBindFramebuffer(GL_READ_FRAMEBUFFER, target_);
            glBlitFramebuffer(0, 0, width_, height_, 0, 0, width_, height_, GL_COLOR_BUFFER_BIT, GL_NEAREST);
            glBindFramebuffer(GL_READ_FRAMEBUFFER, plain);
        } else {
            glBindFramebuffer(GL_READ_FRAMEBUFFER, target_);
        }
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(0, 0, width_, height_, GL_RGBA, GL_UNSIGNED_BYTE, raw.data());
        if (plain) { glDeleteFramebuffers(1, &plain); glDeleteRenderbuffers(1, &color); }
        bind();
        s.rgb.resize(static_cast<size_t>(width_) * static_cast<size_t>(height_) * 3);
        for (size_t y = 0; y < static_cast<size_t>(height_); ++y) for (size_t x = 0; x < static_cast<size_t>(width_); ++x)
            for (size_t c = 0; c < 3; ++c)
                s.rgb[3 * (y * static_cast<size_t>(width_) + x) + c] = raw[4 * ((static_cast<size_t>(height_) - 1 - y) * static_cast<size_t>(width_) + x) + c];
        return s;
    }

private:
    void createContext() {
        const EGLint version[] = {EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 0, EGL_NONE};
        context_ = eglCreateContext(display_, config_, EGL_NO_CONTEXT, version);
        const EGLint size[] = {EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE};
        surface_ = eglCreatePbufferSurface(display_, config_, size);
        eglMakeCurrent(display_, surface_, surface_, context_);
    }
    void destroyContext() {
        if (context_ == EGL_NO_CONTEXT) return;
        release();
        eglMakeCurrent(display_, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        eglDestroySurface(display_, surface_);
        eglDestroyContext(display_, context_);
        context_ = EGL_NO_CONTEXT;
    }
    void release() {
        if (target_) { glDeleteFramebuffers(1, &target_); glDeleteRenderbuffers(1, &color_); glDeleteRenderbuffers(1, &depth_); }
        target_ = color_ = depth_ = 0;
        width_ = height_ = 0;
    }

    EGLDisplay display_ = EGL_NO_DISPLAY;
    EGLConfig  config_  = nullptr;
    EGLContext context_ = EGL_NO_CONTEXT;
    EGLSurface surface_ = EGL_NO_SURFACE;
    GLuint     target_ = 0, color_ = 0, depth_ = 0;
    int        width_ = 0, height_ = 0, samples_ = 0;
};

/// Reads files below a folder, as the app reads its assets.
inline auto folderAssets(std::string folder) {
    return [folder = std::move(folder)](const std::string& name, std::vector<uint8_t>& data) {
        std::ifstream in(folder + "/" + name, std::ios::binary);
        if (!in) return false;
        data.assign(std::istreambuf_iterator<char>(in), {});
        return true;
    };
}

} // namespace miles::view

#endif // MILES_TOOLS_VIEW_OFFSCREEN_HPP
