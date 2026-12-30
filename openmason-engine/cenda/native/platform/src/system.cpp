// The window system: which one, starting and stopping it, and what it has to say.

#include "internal.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string_view>

namespace mason::platform {

namespace {

mpl_log g_log = nullptr;
thread_local std::string g_error;
bool g_started = false;

// With these NVIDIA drivers a program on Wayland crashes in libEGL_nvidia.
constexpr std::array<std::string_view, 5> kNoWayland{"595.71.05", "595.84", "595.91.07", "595.99.02", "595.104.02"};

bool digit(char c) { return c >= '0' && c <= '9'; }

// The first number with dots in it, or "".
std::string_view version_in(std::string_view line) {
    for (std::size_t from = 0; from < line.size(); ++from) {
        std::size_t end = from;
        while (end < line.size() && digit(line[end])) ++end;
        if (end == from) continue;
        bool dots = false;
        while (end + 1 < line.size() && line[end] == '.' && digit(line[end + 1])) {
            dots = true;
            for (++end; end < line.size() && digit(line[end]); ++end) {}
        }
        if (dots) return line.substr(from, end - from);
    }
    return {};
}

std::string wish(const char* wanted) {
    std::string_view w = wanted ? wanted : "";
    while (!w.empty() && static_cast<unsigned char>(w.front()) <= ' ') w.remove_prefix(1);
    while (!w.empty() && static_cast<unsigned char>(w.back()) <= ' ') w.remove_suffix(1);
    std::string out(w);
    std::ranges::transform(out, out.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c; });
    return out;
}

struct Choice {
    int32_t system;
    std::string reason;
    bool warning = false;
};

Choice x11(bool has, const std::string& why) {
    return has ? Choice{MPL_SYSTEM_X11, why} : Choice{MPL_SYSTEM_ANY, "this build has no X11 (wanted: " + why + ")", true};
}

Choice choose(int32_t policy, bool is_linux, const std::string& wanted, const char* driver, bool has_x11, bool has_wayland) {
    if (!is_linux) return {MPL_SYSTEM_ANY, "there is only one here"};
    if (wanted == "any") return {MPL_SYSTEM_ANY, "left to GLFW as asked for"};
    if (wanted == "headless") return {MPL_SYSTEM_HEADLESS, "asked for"};
    if (wanted == "wayland") return has_wayland ? Choice{MPL_SYSTEM_WAYLAND, "asked for"} : Choice{MPL_SYSTEM_ANY, "this build has no Wayland", true};
    if (wanted == "x11") return x11(has_x11, "asked for");
    if (policy == MPL_POLICY_X11) return x11(has_x11, "windows can be dragged out of the main one there");
    if (driver && std::ranges::contains(kNoWayland, std::string_view(driver))) return x11(has_x11, std::format("NVIDIA driver {} crashes on Wayland", driver));
    return {MPL_SYSTEM_ANY, "Wayland on a Wayland desktop"};
}

int glfw_platform(int32_t system) {
    switch (system) {
        case MPL_SYSTEM_X11: return GLFW_PLATFORM_X11;
        case MPL_SYSTEM_WAYLAND: return GLFW_PLATFORM_WAYLAND;
        case MPL_SYSTEM_HEADLESS: return GLFW_PLATFORM_NULL;
        default: return GLFW_ANY_PLATFORM;
    }
}

#ifdef __linux__
constexpr bool kLinux = true;

// NVIDIA's driver reads this when it loads, so it is set before GLFW starts. Threaded, it garbles what Skia paints with the same context.
// Other drivers do not know it.
void no_threaded_gl(bool keep) {
    constexpr const char* kName = "__GL_THREADED_OPTIMIZATIONS";
    if (keep) return;
    if (const char* const set = std::getenv(kName)) {
        info("NVIDIA threaded optimization: {}={} from the environment", kName, set);
    } else if (setenv(kName, "0", 0) != 0) {
        warning("NVIDIA threaded optimization stays on; set {}=0 if text and shapes flicker", kName);
    }
}

std::string loaded_nvidia_driver() {
    std::ifstream file("/proc/driver/nvidia/version");
    const std::string text(std::istreambuf_iterator<char>(file), {});
    const char* const version = mpl_nvidia_version(text.c_str());
    return version ? version : "";
}
#else
constexpr bool kLinux = false;
void no_threaded_gl(bool) {}
std::string loaded_nvidia_driver() { return {}; }
#endif

}  // namespace

void log(int32_t level, const std::string& text) {
    if (g_log) {
        g_log(level, text.c_str());
    } else if (level >= MPL_LOG_WARNING) {
        std::fprintf(stderr, "%s\n", text.c_str());
    }
}

void set_error(std::string text) { g_error = std::move(text); }

int64_t now() { return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

}  // namespace mason::platform

using namespace mason::platform;

extern "C" {

int32_t mpl_abi_version(void) { return MPL_ABI_VERSION; }
void mpl_set_log(mpl_log log) { g_log = log; }
const char* mpl_last_error(void) { return g_error.c_str(); }

int32_t mpl_choose_system(int32_t policy, int32_t is_linux, const char* wanted, const char* driver, int32_t has_x11, int32_t has_wayland, int32_t* is_warning,
                          const char** reason) {
    static thread_local Choice c;
    c = choose(policy, is_linux != 0, wish(wanted), driver, has_x11 != 0, has_wayland != 0);
    if (is_warning) *is_warning = c.warning;
    if (reason) *reason = c.reason.c_str();
    return c.system;
}

const char* mpl_nvidia_version(const char* text) {
    static thread_local std::string version;
    for (std::string_view rest = text ? text : ""; !rest.empty();) {
        const std::size_t end = rest.find('\n');
        const std::string_view line = rest.substr(0, end);
        rest.remove_prefix(end == rest.npos ? rest.size() : end + 1);
        if (!line.contains("NVRM")) continue;  // the other lines have versions of other things
        version = version_in(line);
        if (!version.empty()) return version.c_str();
    }
    return nullptr;
}

int32_t mpl_start(int32_t policy, const char* wanted, int32_t keep_threaded_gl) {
    if (g_started) return 1;
    glfwSetErrorCallback([](int code, const char* text) {
        set_error(text);
        warning("GLFW {:#x}: {}", static_cast<unsigned>(code), text);
    });
    no_threaded_gl(keep_threaded_gl != 0);
    const std::string w = wish(wanted);
    const std::string driver = kLinux && policy == MPL_POLICY_WAYLAND && (w.empty() || w == "auto") ? loaded_nvidia_driver() : "";
    Choice c = choose(policy, kLinux, w, driver.empty() ? nullptr : driver.c_str(), glfwPlatformSupported(GLFW_PLATFORM_X11), glfwPlatformSupported(GLFW_PLATFORM_WAYLAND));
    if (!kLinux && w == "headless") c = {MPL_SYSTEM_HEADLESS, "asked for"};
    if (c.warning) warning("Window system: {}", c.reason);
    else if (c.system != MPL_SYSTEM_ANY) info("Window system chosen: {}", c.reason);
    glfwInitHint(GLFW_PLATFORM, glfw_platform(c.system));
    if (!glfwInit()) {
        if (c.system == MPL_SYSTEM_ANY || c.system == MPL_SYSTEM_HEADLESS) return 0;
        warning("The chosen window system does not answer; trying the standard one");
        glfwInitHint(GLFW_PLATFORM, GLFW_ANY_PLATFORM);
        if (!glfwInit()) return 0;
    }
    g_started = true;
    info("Window system: {}{}{}", mpl_system_name(), driver.empty() ? "" : ", NVIDIA driver ", driver);
    return 1;
}

void mpl_stop(void) {
    if (!g_started) return;
    close_windows();
    glfwTerminate();
    g_started = false;
}

int32_t mpl_system(void) {
    if (!g_started) return MPL_SYSTEM_ANY;
    switch (glfwGetPlatform()) {
        case GLFW_PLATFORM_X11: return MPL_SYSTEM_X11;
        case GLFW_PLATFORM_WAYLAND: return MPL_SYSTEM_WAYLAND;
        case GLFW_PLATFORM_NULL: return MPL_SYSTEM_HEADLESS;
        case GLFW_PLATFORM_WIN32: return MPL_SYSTEM_WINDOWS;
        case GLFW_PLATFORM_COCOA: return MPL_SYSTEM_MACOS;
        default: return MPL_SYSTEM_ANY;
    }
}

const char* mpl_system_name(void) {
    constexpr const char* kNames[] = {"none", "X11", "Wayland", "headless", "Win32", "Cocoa"};
    return kNames[mpl_system()];
}

}  // extern "C"
