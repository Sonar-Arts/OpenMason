// The editor's main window: one of the engine's platform layer (mason/platform.h), with GL 3.3. On Linux that is X11, XWayland on a Wayland desktop,
// because a panel dragged out of the editor is a window it places itself; $OPENMASON_WINDOW_SYSTEM (x11, wayland, headless, any) says otherwise.
#pragma once

#include "core/files.hpp"

struct GLFWwindow;
struct mpl_window;

namespace mason::editor {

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

    GLFWwindow* handle() const;  // for ImGui
    void poll();  // what happened since the last time; waits a little while it is minimized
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
    mpl_window* window_ = nullptr;
    int width_ = 0, height_ = 0;
    bool maximized_ = false;
};

}  // namespace mason::editor
