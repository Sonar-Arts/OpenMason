#include "core/log.hpp"

#include <cstdio>

namespace mason::editor {

Log& Log::instance() {
    static Log log;
    return log;
}

void Log::write(Level level, std::string text) {
    constexpr const char* names[] = {"INFO ", "WARN ", "ERROR"};
    const std::scoped_lock lock(mutex_);
    if (level >= least_.load()) std::fprintf(stderr, "%s %s\n", names[static_cast<int>(level)], text.c_str());
    lines_.push_back({level, std::move(text)});
    if (lines_.size() > 1000) lines_.pop_front();
}

std::deque<LogLine> Log::lines() const {
    const std::scoped_lock lock(mutex_);
    return lines_;
}

}  // namespace mason::editor
