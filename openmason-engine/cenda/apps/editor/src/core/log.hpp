// The editor's log: standard error, and the last lines for the Log panel.
#pragma once

#include <atomic>
#include <deque>
#include <format>
#include <mutex>
#include <string>

namespace mason::editor {

enum class Level { info, warning, error };

struct LogLine {
    Level level;
    std::string text;
};

class Log {
public:
    static Log& instance();
    void write(Level level, std::string text);
    void print_from(Level least) { least_ = least; }  // on standard error; all of it is kept
    std::deque<LogLine> lines() const;

private:
    mutable std::mutex mutex_;
    std::deque<LogLine> lines_;
    std::atomic<Level> least_ = Level::info;
};

template <typename... Args>
void log_info(std::format_string<Args...> f, Args&&... args) {
    Log::instance().write(Level::info, std::format(f, std::forward<Args>(args)...));
}
template <typename... Args>
void log_warning(std::format_string<Args...> f, Args&&... args) {
    Log::instance().write(Level::warning, std::format(f, std::forward<Args>(args)...));
}
template <typename... Args>
void log_error(std::format_string<Args...> f, Args&&... args) {
    Log::instance().write(Level::error, std::format(f, std::forward<Args>(args)...));
}

}  // namespace mason::editor
