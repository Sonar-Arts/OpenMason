// The window system: which one on Linux, the main window and its GL 3.3 context, and what the NVIDIA driver must not do.
#pragma once

#include "core/files.hpp"

struct GLFWwindow;

namespace mason::editor {

// Which window system GLFW is told to use. A Wayland program may not place its own windows, and a panel dragged out of the
// editor is one, so on Linux it is X11 (XWayland on a Wayland desktop) unless somebody says otherwise.
enum class Backend { standard, x11, wayland, headless };
struct BackendChoice {
    Backend backend;
    std::string note;  // why it is not what was asked for
};
// wanted: $OPENMASON_WINDOW_SYSTEM, "" / "auto", "any", "x11", "wayland" or "headless".
BackendChoice choose_backend(std::string_view wanted, bool linux_desktop, bool has_x11, bool has_wayland);

class Window {
public:
    struct Options {
        std::string title = "Open Mason";
        int width = 1600, height = 900;
        bool maximized = false, visible = true, vsync = true;
        bool display_scale = false;  // the size is in the display's own units
        bool headless = false;  // no desktop at all: GLFW's null platform, drawing into textures only
    };
    explicit Window(const Options& options);  // throws std::runtime_error
    ~Window();
    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;

    GLFWwindow* handle() const { return window_; }
    void set_title(const std::string& title);
    void set_vsync(bool on);
    bool should_close() const;
    void set_should_close(bool close);
    // Its size when it is not maximized.
    struct Size {
        int width, height;
        bool maximized;
    };
    Size size() const { return {width_, height_, maximized_}; }

private:
    GLFWwindow* window_ = nullptr;
    int width_ = 0, height_ = 0;
    bool maximized_ = false;
};

}  // namespace mason::editor
