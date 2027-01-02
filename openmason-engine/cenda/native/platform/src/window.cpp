// Windows and their events.

#include "internal.hpp"

#include "glfw_window.hpp"

#include <algorithm>
#include <cstddef>
#include <deque>

// The Java binding (Window, WindowSpec) reads these by their offsets.
static_assert(sizeof(mpl_window_desc) == 72 && offsetof(mpl_window_desc, width) == 16 && offsetof(mpl_window_desc, flags) == 48);
static_assert(sizeof(mpl_window_state) == 408 && offsetof(mpl_window_state, scale_x) == 16 && offsetof(mpl_window_state, refresh_hz) == 48 && offsetof(mpl_window_state, keys) == 56);
static_assert(sizeof(mpl_event) == 48 && offsetof(mpl_event, type) == 8 && offsetof(mpl_event, x) == 32);
static_assert(sizeof(mpl_look) == 12 && sizeof(mpl_pads) == 8 && sizeof(mpl_frames) == 24 && offsetof(mpl_frames, most_delta) == 16);

namespace mason::platform {

namespace {

struct Waiting {
    mpl_event event;
    double cursor_x, cursor_y;  // when it happened: a click counts where it was made
};
std::deque<Waiting> g_events;

mpl_window* of(GLFWwindow* glfw) {
    auto& all = windows();
    const auto at = std::ranges::find(all, glfw, [](const auto& w) { return w->glfw; });
    if (at != all.end()) return at->get();
    return all.empty() ? nullptr : all.front().get();  // a window the editor's interface made passes on what it gets
}

void add(GLFWwindow* glfw, mpl_event e) {
    e.window = of(glfw);
    if (!e.window) return;
    double x = 0, y = 0;
    if (e.type == MPL_EVENT_CURSOR) {
        x = e.x, y = e.y;
    } else if (e.type == MPL_EVENT_BUTTON || e.type == MPL_EVENT_SCROLL) {
        glfwGetCursorPos(e.window->glfw, &x, &y);
    }
    g_events.push_back({e, x, y});
}

mpl_event event(int32_t type, int32_t a = 0, int32_t b = 0, int32_t c = 0, int32_t d = 0) { return {nullptr, type, a, b, c, d, 0, 0, 0}; }

template <class F>
F gl(const char* name) { return reinterpret_cast<F>(glfwGetProcAddress(name)); }

void set_viewport(const mpl_window& w) {
    if (glfwGetCurrentContext() != w.glfw) return;
    if (const auto viewport = gl<void (*)(int, int, int, int)>("glViewport")) viewport(0, 0, w.state.width, w.state.height);
}

void set_scale(mpl_window_state& s) {
    s.scale_x = mpl_scale(s.width, s.window_width);
    s.scale_y = mpl_scale(s.height, s.window_height);
}

GLFWmonitor* monitor_of(const mpl_window& w) {
    int count = 0;
    GLFWmonitor** const all = glfwGetMonitors(&count);
    GLFWmonitor* best = glfwGetPrimaryMonitor();
    const bool wayland = glfwGetPlatform() == GLFW_PLATFORM_WAYLAND;
    int32_t window[4]{};
    if (!wayland) {
        glfwGetWindowPos(w.glfw, &window[0], &window[1]);
        glfwGetWindowSize(w.glfw, &window[2], &window[3]);
    }
    int64_t most = -1;
    for (int i = 0; i < count; ++i) {
        const GLFWvidmode* const mode = glfwGetVideoMode(all[i]);
        if (!mode) continue;
        int32_t monitor[4]{0, 0, mode->width, mode->height};
        // Wayland does not say where a window is: a cap that is too high does no harm there, one of a slow second monitor does.
        int64_t value = mode->refreshRate;
        if (!wayland) {
            glfwGetMonitorPos(all[i], &monitor[0], &monitor[1]);
            value = mpl_overlap(window, monitor);
        }
        if (value > most) {
            most = value;
            best = all[i];
        }
    }
    return best;
}

void read_refresh(mpl_window& w) {
    GLFWmonitor* const monitor = monitor_of(w);
    const GLFWvidmode* const mode = monitor ? glfwGetVideoMode(monitor) : nullptr;
    if (!mode || mode->refreshRate <= 0 || mode->refreshRate == w.state.refresh_hz) return;
    w.state.refresh_hz = mode->refreshRate;
    info("Monitor refresh rate: {} Hz", mode->refreshRate);
}

// On the first monitor's area without panels. That monitor need not be at the origin of the desktop.
void center(const mpl_window& w) {
    if (glfwGetPlatform() == GLFW_PLATFORM_WAYLAND) return;
    GLFWmonitor* const monitor = glfwGetPrimaryMonitor();
    if (!monitor) return warning("No monitor; the window stays where it is");
    int x = 0, y = 0, width = 0, height = 0, own_width = 0, own_height = 0;
    glfwGetMonitorWorkarea(monitor, &x, &y, &width, &height);
    if (width <= 0 || height <= 0) {  // some drivers, XWayland
        const GLFWvidmode* const mode = glfwGetVideoMode(monitor);
        if (!mode) return warning("The monitor does not say how large it is; the window stays where it is");
        width = mode->width, height = mode->height;
        glfwGetMonitorPos(monitor, &x, &y);
    }
    glfwGetWindowSize(w.glfw, &own_width, &own_height);
    glfwSetWindowPos(w.glfw, x + (width - own_width) / 2, y + (height - own_height) / 2);
}

void listen_to(GLFWwindow* g) {
    glfwSetKeyCallback(g, [](GLFWwindow* w, int key, int scancode, int action, int mods) { add(w, event(MPL_EVENT_KEY, key, scancode, action, mods)); });
    glfwSetCharCallback(g, [](GLFWwindow* w, unsigned c) { add(w, event(MPL_EVENT_CHARACTER, static_cast<int32_t>(c))); });
    glfwSetMouseButtonCallback(g, [](GLFWwindow* w, int button, int action, int mods) { add(w, event(MPL_EVENT_BUTTON, button, action, mods)); });
    glfwSetCursorPosCallback(g, [](GLFWwindow* w, double x, double y) {
        mpl_event e = event(MPL_EVENT_CURSOR);
        e.x = x, e.y = y;
        add(w, e);
    });
    glfwSetScrollCallback(g, [](GLFWwindow* w, double x, double y) {
        mpl_event e = event(MPL_EVENT_SCROLL);
        e.x = x, e.y = y;
        add(w, e);
    });
    glfwSetWindowFocusCallback(g, [](GLFWwindow* w, int focused) { add(w, event(MPL_EVENT_FOCUS, focused)); });
    glfwSetFramebufferSizeCallback(g, [](GLFWwindow* w, int width, int height) { add(w, event(MPL_EVENT_PIXELS, width, height)); });
    glfwSetWindowSizeCallback(g, [](GLFWwindow* w, int width, int height) {
        add(w, event(MPL_EVENT_SIZE, width, height, glfwGetWindowAttrib(w, GLFW_MAXIMIZED), glfwGetWindowAttrib(w, GLFW_ICONIFIED)));
    });
    glfwSetWindowPosCallback(g, [](GLFWwindow* w, int, int) {
        if (mpl_window* const m = of(w)) read_refresh(*m);
    });
    glfwSetWindowCloseCallback(g, [](GLFWwindow* w) {
        if (const mpl_window* const m = of(w); m && m->asks_to_close) glfwSetWindowShouldClose(w, GLFW_FALSE);
        add(w, event(MPL_EVENT_CLOSE));
    });
}

void set_hints(const mpl_window_desc& d) {
    const auto has = [&](int32_t flag) { return (d.flags & flag) != 0; };
    glfwDefaultWindowHints();
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);  // shown when it is ready
    glfwWindowHint(GLFW_RESIZABLE, !has(MPL_WINDOW_FIXED));
    glfwWindowHint(GLFW_MAXIMIZED, has(MPL_WINDOW_MAXIMIZED));
    glfwWindowHint(GLFW_SCALE_TO_MONITOR, has(MPL_WINDOW_DISPLAY_SCALE));
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, d.gl_major);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, d.gl_minor);
    if (d.gl_major > 3 || (d.gl_major == 3 && d.gl_minor >= 2)) {
        glfwWindowHint(GLFW_OPENGL_PROFILE, has(MPL_WINDOW_COMPATIBILITY) ? GLFW_OPENGL_COMPAT_PROFILE : GLFW_OPENGL_CORE_PROFILE);
    }
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, has(MPL_WINDOW_FORWARD));
    glfwWindowHint(GLFW_OPENGL_DEBUG_CONTEXT, has(MPL_WINDOW_DEBUG));
    if (glfwGetPlatform() == GLFW_PLATFORM_NULL) glfwWindowHint(GLFW_CONTEXT_CREATION_API, GLFW_EGL_CONTEXT_API);  // it has no GL of its own
    if (d.app_id) {
        glfwWindowHintString(GLFW_WAYLAND_APP_ID, d.app_id);
        glfwWindowHintString(GLFW_X11_CLASS_NAME, d.app_id);
    }
}

void set_icon(GLFWwindow* g, const mpl_window_desc& d) {
    if (!d.icon || (glfwGetPlatform() != GLFW_PLATFORM_X11 && glfwGetPlatform() != GLFW_PLATFORM_WIN32)) return;
    const GLFWimage image{d.icon_width, d.icon_height, const_cast<unsigned char*>(d.icon)};
    glfwSetWindowIcon(g, 1, &image);
}

#ifdef _WIN32
#define MPL_GL_CALL __stdcall
#else
#define MPL_GL_CALL
#endif

void log_driver_messages() {
    constexpr unsigned kOutput = 0x92E0, kSynchronous = 0x8242, kNotification = 0x826B;
    using Listener = void(MPL_GL_CALL*)(unsigned source, unsigned type, unsigned id, unsigned severity, int length, const char* text, const void* user);
    const auto listen = gl<void(MPL_GL_CALL*)(Listener, const void*)>("glDebugMessageCallback");
    const auto enable = gl<void(MPL_GL_CALL*)(unsigned)>("glEnable");
    const int major = glfwGetWindowAttrib(glfwGetCurrentContext(), GLFW_CONTEXT_VERSION_MAJOR);
    const int minor = glfwGetWindowAttrib(glfwGetCurrentContext(), GLFW_CONTEXT_VERSION_MINOR);
    if (!listen || !enable || (major * 10 + minor < 43 && !glfwExtensionSupported("GL_KHR_debug"))) return warning("This driver reports no errors by itself");
    enable(kOutput);
    enable(kSynchronous);  // so that the call that caused it is still on the stack
    listen([](unsigned, unsigned, unsigned, unsigned severity, int length, const char* text, const void*) {
        if (severity != kNotification) log(MPL_LOG_GL, length < 0 ? std::string(text) : std::string(text, static_cast<std::size_t>(length)));
    }, nullptr);
}

}  // namespace

std::vector<std::unique_ptr<mpl_window>>& windows() {
    static std::vector<std::unique_ptr<mpl_window>> all;
    return all;
}

void close_windows() {
    while (!windows().empty()) mpl_window_destroy(windows().back().get());
}

void drop_cursor_events(const mpl_window* w) {
    std::erase_if(g_events, [&](const Waiting& e) { return e.event.window == w && e.event.type == MPL_EVENT_CURSOR; });
}

GLFWwindow* glfw_window(const mpl_window* w) { return w->glfw; }

}  // namespace mason::platform

using namespace mason::platform;

extern "C" {

mpl_window* mpl_window_create(const mpl_window_desc* desc) {
    if (!desc || !desc->title || desc->width <= 0 || desc->height <= 0) {
        set_error("a window needs a title and a size");
        return nullptr;
    }
    if (mpl_system() == MPL_SYSTEM_ANY) {
        set_error("mpl_start comes first");
        return nullptr;
    }
    const mpl_window_desc& d = *desc;
    set_hints(d);
    GLFWwindow* g = glfwCreateWindow(d.width, d.height, d.title, nullptr, nullptr);
    if (!g && d.fallback_width > 0 && d.fallback_height > 0) {
        warning("No window of {} x {}; trying {} x {}", d.width, d.height, d.fallback_width, d.fallback_height);
        g = glfwCreateWindow(d.fallback_width, d.fallback_height, d.title, nullptr, nullptr);
    }
    // Hints stay, and a window that the editor's interface makes later goes by them: it must not open maximized.
    glfwWindowHint(GLFW_MAXIMIZED, GLFW_FALSE);
    if (!g) return nullptr;
    if (d.min_width > 0 || d.min_height > 0) {
        glfwSetWindowSizeLimits(g, d.min_width > 0 ? d.min_width : GLFW_DONT_CARE, d.min_height > 0 ? d.min_height : GLFW_DONT_CARE, GLFW_DONT_CARE, GLFW_DONT_CARE);
    }
    set_icon(g, d);
    mpl_window& w = *windows().emplace_back(std::make_unique<mpl_window>());
    w.glfw = g;
    w.state.refresh_hz = 60;
    listen_to(g);
    if (d.flags & MPL_WINDOW_CENTERED) center(w);
    read_refresh(w);
    glfwSetMonitorCallback([](GLFWmonitor*, int) {
        for (const auto& each : windows()) read_refresh(*each);
    });
    glfwMakeContextCurrent(g);
    glfwSwapInterval(d.swap_interval);
    if (!(d.flags & MPL_WINDOW_HIDDEN)) glfwShowWindow(g);
    if (d.flags & MPL_WINDOW_DEBUG) log_driver_messages();
    mpl_window_sync(&w);
    glfwGetCursorPos(g, &w.state.cursor_x, &w.state.cursor_y);
    info("Window: {} x {}, framebuffer: {} x {}", w.state.window_width, w.state.window_height, w.state.width, w.state.height);
    return &w;
}

void mpl_window_destroy(mpl_window* w) {
    if (!w) return;
    std::erase_if(g_events, [&](const Waiting& e) { return e.event.window == w; });
    glfwDestroyWindow(w->glfw);
    std::erase_if(windows(), [&](const auto& each) { return each.get() == w; });
}

const mpl_window_state* mpl_window_get_state(const mpl_window* w) { return &w->state; }
int32_t mpl_window_focused(const mpl_window* w) { return glfwGetWindowAttrib(w->glfw, GLFW_FOCUSED); }
int32_t mpl_window_maximized(const mpl_window* w) { return glfwGetWindowAttrib(w->glfw, GLFW_MAXIMIZED); }
void mpl_window_size(const mpl_window* w, int32_t* width, int32_t* height) { glfwGetWindowSize(w->glfw, width, height); }
void mpl_window_resize(mpl_window* w, int32_t width, int32_t height) { glfwSetWindowSize(w->glfw, width, height); }

void mpl_window_sync(mpl_window* w) {
    mpl_window_state& s = w->state;
    glfwGetFramebufferSize(w->glfw, &s.width, &s.height);
    glfwGetWindowSize(w->glfw, &s.window_width, &s.window_height);
    set_viewport(*w);
    set_scale(s);
    std::erase_if(g_events, [&](const Waiting& e) { return e.event.window == w && e.event.type == MPL_EVENT_PIXELS; });  // older than this
    read_refresh(*w);  // it may be on another monitor now
}

void mpl_window_set_fullscreen(mpl_window* w, int32_t fullscreen) {
    if ((fullscreen != 0) == (mpl_window_fullscreen(w) != 0)) return;
    auto& [x, y, width, height] = w->before;
    if (!fullscreen) return glfwSetWindowMonitor(w->glfw, nullptr, x, y, width, height, GLFW_DONT_CARE);
    GLFWmonitor* const monitor = monitor_of(*w);
    const GLFWvidmode* const mode = monitor ? glfwGetVideoMode(monitor) : nullptr;
    if (!mode) return warning("No monitor; the window does not become fullscreen");
    if (glfwGetPlatform() != GLFW_PLATFORM_WAYLAND) glfwGetWindowPos(w->glfw, &x, &y);
    glfwGetWindowSize(w->glfw, &width, &height);
    glfwSetWindowAttrib(w->glfw, GLFW_AUTO_ICONIFY, GLFW_FALSE);
    glfwSetWindowMonitor(w->glfw, monitor, 0, 0, mode->width, mode->height, mode->refreshRate);
}

int32_t mpl_window_fullscreen(const mpl_window* w) { return glfwGetWindowMonitor(w->glfw) != nullptr; }

void mpl_window_set_title(mpl_window* w, const char* title) { glfwSetWindowTitle(w->glfw, title); }
int32_t mpl_window_closing(const mpl_window* w) { return glfwWindowShouldClose(w->glfw); }
void mpl_window_close(mpl_window* w, int32_t closing) { glfwSetWindowShouldClose(w->glfw, closing); }
void mpl_window_ask_to_close(mpl_window* w, int32_t ask) { w->asks_to_close = ask != 0; }
void mpl_window_swap(mpl_window* w) { glfwSwapBuffers(w->glfw); }
void mpl_window_swap_interval(mpl_window*, int32_t interval) { glfwSwapInterval(interval); }
int32_t mpl_window_is_current(const mpl_window* w) { return glfwGetCurrentContext() == w->glfw; }
void mpl_window_make_current(mpl_window* w) { glfwMakeContextCurrent(w ? w->glfw : nullptr); }
void* mpl_gl_function(const char* name) { return gl<void*>(name); }

void mpl_poll(void) { glfwPollEvents(); }
void mpl_wait(double seconds) { glfwWaitEventsTimeout(seconds); }

int32_t mpl_next(mpl_event* out) {
    if (g_events.empty()) return 0;
    const Waiting next = g_events.front();
    g_events.pop_front();
    const mpl_event& e = next.event;
    mpl_window_state& s = e.window->state;
    switch (e.type) {
        case MPL_EVENT_KEY:
            if (e.a >= 0 && e.a <= GLFW_KEY_LAST) s.keys[e.a] = e.c != GLFW_RELEASE;
            break;
        case MPL_EVENT_BUTTON:
        case MPL_EVENT_CURSOR:
        case MPL_EVENT_SCROLL:
            s.cursor_x = next.cursor_x, s.cursor_y = next.cursor_y;
            break;
        case MPL_EVENT_PIXELS:
            s.width = e.a, s.height = e.b;
            set_viewport(*e.window);
            set_scale(s);
            break;
        case MPL_EVENT_SIZE:
            s.window_width = e.a, s.window_height = e.b;
            set_scale(s);
            break;
        default: break;
    }
    *out = e;
    return 1;
}

double mpl_scale(int32_t pixels, int32_t units) { return units > 0 ? static_cast<double>(pixels) / units : 1.0; }

int64_t mpl_overlap(const int32_t a[4], const int32_t b[4]) {
    const int32_t x = std::max(0, std::min(a[0] + a[2], b[0] + b[2]) - std::max(a[0], b[0]));
    const int32_t y = std::max(0, std::min(a[1] + a[3], b[1] + b[3]) - std::max(a[1], b[1]));
    return static_cast<int64_t>(x) * y;
}

}  // extern "C"
