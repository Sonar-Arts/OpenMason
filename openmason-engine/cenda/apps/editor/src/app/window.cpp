#include "app/window.hpp"

#include "app/key_tap.hpp"
#include "core/embedded.hpp"
#include "core/log.hpp"
#include "glfw_window.hpp"
#include "mason/platform.h"
#include "omformat/image.hpp"
#include "view/gl.hpp"

#include <cstdlib>
#include <span>
#include <stdexcept>

namespace mason::editor {

namespace {
std::runtime_error failed(const char* what) { return std::runtime_error(std::string(what) + ": " + mpl_last_error()); }
}  // namespace

Window::Window(const Options& o) {
    mpl_set_log([](int32_t level, const char* text) { level >= MPL_LOG_WARNING ? log_warning("{}", text) : log_info("{}", text); });
    const char* const named = std::getenv("OPENMASON_WINDOW_SYSTEM");
    if (!mpl_start(MPL_POLICY_X11, o.headless ? "headless" : named, 0)) throw failed("GLFW does not start");
    if (mpl_system() == MPL_SYSTEM_WAYLAND) log_warning("On Wayland panels cannot be dragged out of the window");
    mpl_window_desc d{};
    d.title = o.title.c_str();
    d.app_id = "openmason";
    d.width = o.width;
    d.height = o.height;
    d.gl_major = d.gl_minor = 3;
    d.flags = MPL_WINDOW_FORWARD | (o.visible ? 0 : MPL_WINDOW_HIDDEN) | (o.maximized && o.visible ? MPL_WINDOW_MAXIMIZED : 0) | (o.display_scale ? MPL_WINDOW_DISPLAY_SCALE : 0);
    d.swap_interval = o.vsync;
    cenda::omformat::RgbaImage icon;
    if (const auto png = embedded_file("/icons/logo.png"); png && cenda::omformat::decode_image(std::as_bytes(std::span(*png)), icon)) {
        d.icon = icon.pixels.data();
        d.icon_width = icon.width;
        d.icon_height = icon.height;
    }
    window_ = mpl_window_create(&d);
    if (!window_) {
        const std::runtime_error e = failed("no window with OpenGL 3.3");
        mpl_stop();
        throw e;
    }
    width_ = o.width;
    height_ = o.height;
    maximized_ = o.maximized;
    try {
        load_gl();
    } catch (...) {
        mpl_stop();
        throw;
    }
    log_info("OpenGL: {}", reinterpret_cast<const char*>(glGetString(GL_RENDERER)));
}

Window::~Window() {
    mpl_window_destroy(window_);
    mpl_stop();
}

GLFWwindow* Window::handle() const { return platform::glfw_window(window_); }

void Window::poll() {
    glfwGetWindowAttrib(handle(), GLFW_ICONIFIED) ? mpl_wait(0.2) : mpl_poll();
    for (mpl_event e; mpl_next(&e);) {
        KeyTap::tell(e);
        if (e.type != MPL_EVENT_SIZE) continue;
        maximized_ = e.c != 0;
        if (maximized_ || e.a <= 0 || e.b <= 0 || e.d) continue;
        width_ = e.a;
        height_ = e.b;
    }
}

void Window::set_title(const std::string& title) { mpl_window_set_title(window_, title.c_str()); }
void Window::set_vsync(bool on) { mpl_window_swap_interval(window_, on ? 1 : 0); }
bool Window::should_close() const { return mpl_window_closing(window_); }
void Window::set_should_close(bool close) { mpl_window_close(window_, close); }

}  // namespace mason::editor
