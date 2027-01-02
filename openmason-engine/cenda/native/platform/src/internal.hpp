// What the parts of the platform layer share.
#pragma once

#include "mason/platform.h"

#include <cstdint>
#include <format>
#include <memory>
#include <string>
#include <utility>
#include <vector>

// It would bring a GL header along: whoever draws has its own.
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

struct mpl_window {
    GLFWwindow* glfw = nullptr;
    mpl_window_state state{};
    bool asks_to_close = false;
    int32_t before[4]{};  // x y width height, for the way back from fullscreen
};

namespace mason::platform {

void log(int32_t level, const std::string& text);
template <class... A>
void info(std::format_string<A...> f, A&&... a) { log(MPL_LOG_INFO, std::format(f, std::forward<A>(a)...)); }
template <class... A>
void warning(std::format_string<A...> f, A&&... a) { log(MPL_LOG_WARNING, std::format(f, std::forward<A>(a)...)); }

void set_error(std::string text);

std::vector<std::unique_ptr<mpl_window>>& windows();
void close_windows();
// Cursor events that are still waiting mean nothing any more.
void drop_cursor_events(const mpl_window* w);

int64_t now();

}  // namespace mason::platform
