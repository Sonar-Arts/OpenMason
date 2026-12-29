#include "app/window.hpp"

#include "app/key_tap.hpp"
#include "core/embedded.hpp"
#include "core/log.hpp"
#include "omformat/image.hpp"
#include "view/gl.hpp"

#include <cstdlib>
#include <span>
#include <stdexcept>

namespace mason::editor {

BackendChoice choose_backend(std::string_view wanted, bool linux_desktop, bool has_x11, bool has_wayland) {
    const std::string w = lower(wanted);
    if (w == "headless") return {Backend::headless, {}};
    if (!linux_desktop || w == "any") return {Backend::standard, {}};
    if (w == "wayland") {
        return has_wayland ? BackendChoice{Backend::wayland, "panels cannot be dragged out of the window"}
                           : BackendChoice{Backend::standard, "this build has no Wayland"};
    }
    if (has_x11) return {Backend::x11, w.empty() || w == "auto" || w == "x11" ? "" : "unknown window system " + w};
    return {Backend::standard, "this build has no X11; panels may not drag out of the window"};
}

namespace {
// Only these two let a program set it; elsewhere it comes with the installed application.
void set_icon(GLFWwindow* window) {
    if (glfwGetPlatform() != GLFW_PLATFORM_X11 && glfwGetPlatform() != GLFW_PLATFORM_WIN32) return;
    const auto png = embedded_file("/icons/logo.png");
    cenda::omformat::RgbaImage image;
    if (!png || !cenda::omformat::decode_image(std::as_bytes(std::span(*png)), image)) return;
    const GLFWimage icon{image.width, image.height, image.pixels.data()};
    glfwSetWindowIcon(window, 1, &icon);
}
}  // namespace

Window::Window(const Options& o) {
    glfwSetErrorCallback([](int code, const char* text) { log_warning("GLFW {:#x}: {}", static_cast<unsigned>(code), text); });
#ifdef __linux__
    // NVIDIA's threaded dispatch corrupts what Skia draws with this context. The driver reads the variable when it loads, so
    // it is set before GLFW; a value from outside stays. Other drivers do not know it.
    setenv("__GL_THREADED_OPTIMIZATIONS", "0", 0);
    constexpr bool linux_desktop = true;
#else
    constexpr bool linux_desktop = false;
#endif
    const char* named = std::getenv("OPENMASON_WINDOW_SYSTEM");
    BackendChoice choice = choose_backend(o.headless ? "headless" : named ? named : "", linux_desktop,
                                          glfwPlatformSupported(GLFW_PLATFORM_X11), glfwPlatformSupported(GLFW_PLATFORM_WAYLAND));
    if (!choice.note.empty()) log_warning("Window system: {}", choice.note);
    constexpr int platforms[] = {GLFW_ANY_PLATFORM, GLFW_PLATFORM_X11, GLFW_PLATFORM_WAYLAND, GLFW_PLATFORM_NULL};
    glfwInitHint(GLFW_PLATFORM, platforms[static_cast<int>(choice.backend)]);
    if (!glfwInit()) {
        if (choice.backend == Backend::headless || choice.backend == Backend::standard) throw std::runtime_error("GLFW does not start");
        log_warning("The chosen window system does not answer; trying the standard one");
        glfwInitHint(GLFW_PLATFORM, GLFW_ANY_PLATFORM);
        if (!glfwInit()) throw std::runtime_error("GLFW does not start: no display");
    }
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GLFW_TRUE);
    glfwWindowHint(GLFW_VISIBLE, o.visible);
    glfwWindowHint(GLFW_MAXIMIZED, o.maximized && o.visible);
    glfwWindowHint(GLFW_SCALE_TO_MONITOR, o.display_scale);
    glfwWindowHintString(GLFW_X11_CLASS_NAME, "openmason");
    glfwWindowHintString(GLFW_WAYLAND_APP_ID, "openmason");
    if (glfwGetPlatform() == GLFW_PLATFORM_NULL) glfwWindowHint(GLFW_CONTEXT_CREATION_API, GLFW_EGL_CONTEXT_API);
    window_ = glfwCreateWindow(o.width, o.height, o.title.c_str(), nullptr, nullptr);
    glfwWindowHint(GLFW_MAXIMIZED, GLFW_FALSE);  // hints stay: every panel dragged out would open maximized, black around the panel
    if (!window_) {
        glfwTerminate();
        throw std::runtime_error("no window with OpenGL 3.3");
    }
    set_icon(window_);
    width_ = o.width;
    height_ = o.height;
    maximized_ = o.maximized;
    glfwSetWindowUserPointer(window_, this);
    glfwSetWindowSizeCallback(window_, [](GLFWwindow* w, int width, int height) {
        auto& self = *static_cast<Window*>(glfwGetWindowUserPointer(w));
        self.maximized_ = glfwGetWindowAttrib(w, GLFW_MAXIMIZED) != 0;
        if (self.maximized_ || width <= 0 || height <= 0 || glfwGetWindowAttrib(w, GLFW_ICONIFIED)) return;
        self.width_ = width;
        self.height_ = height;
    });
    KeyTap::listen(window_);
    glfwMakeContextCurrent(window_);
    set_vsync(o.vsync);
    try {
        load_gl();
    } catch (...) {
        glfwDestroyWindow(window_);
        glfwTerminate();
        throw;
    }
    const char* names[] = {"Win32", "Cocoa", "Wayland", "X11", "none"};
    const int platform = glfwGetPlatform();
    log_info("Window system: {}. OpenGL: {}",
             platform >= GLFW_PLATFORM_WIN32 && platform <= GLFW_PLATFORM_NULL ? names[platform - GLFW_PLATFORM_WIN32] : "?",
             reinterpret_cast<const char*>(glGetString(GL_RENDERER)));
}

Window::~Window() {
    glfwDestroyWindow(window_);
    glfwTerminate();
}

void Window::set_title(const std::string& title) { glfwSetWindowTitle(window_, title.c_str()); }
void Window::set_vsync(bool on) { glfwSwapInterval(on ? 1 : 0); }
bool Window::should_close() const { return glfwWindowShouldClose(window_); }
void Window::set_should_close(bool close) { glfwSetWindowShouldClose(window_, close); }

}  // namespace mason::editor
