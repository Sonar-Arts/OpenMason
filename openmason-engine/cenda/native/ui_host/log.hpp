// Where this code writes what a developer should read: the editor's log, or the logger of the program that loaded libmason_paint.
#pragma once

#include <exception>
#include <format>
#include <string>
#include <string_view>

namespace mason::ui::host {

enum class LogLevel { info, warning, error };
using LogSink = void (*)(void* user, LogLevel level, const std::string& line);

// For the whole program; null: standard error. From any thread, and called from any.
void set_log(LogSink sink, void* user = nullptr);
void log(LogLevel level, const std::string& line);

template <typename... Args>
void log_warning(std::format_string<Args...> f, Args&&... args) {
    log(LogLevel::warning, std::format(f, std::forward<Args>(args)...));
}
template <typename... Args>
void log_error(std::format_string<Args...> f, Args&&... args) {
    log(LogLevel::error, std::format(f, std::forward<Args>(args)...));
}

// Why something failed, to show: of a document that cannot be read or written also its errors, the first five.
std::string reason(const std::exception& e);

}  // namespace mason::ui::host
