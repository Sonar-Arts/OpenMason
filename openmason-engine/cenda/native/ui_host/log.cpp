#include "ui_host/log.hpp"

#include "record.hpp"

#include <cstdio>
#include <mutex>

namespace mason::ui::host {

namespace {
std::mutex g_lock;
LogSink g_sink = nullptr;
void* g_user = nullptr;
}  // namespace

void set_log(LogSink sink, void* user) {
    const std::lock_guard lock(g_lock);
    g_sink = sink;
    g_user = user;
}

void log(LogLevel level, const std::string& line) {
    LogSink sink;
    void* user;
    {
        const std::lock_guard lock(g_lock);
        sink = g_sink;
        user = g_user;
    }
    if (sink != nullptr) sink(user, level, line);
    else std::fprintf(stderr, "%s\n", line.c_str());
}

std::string reason(const std::exception& e) {
    std::string out = e.what();
    const auto* format = dynamic_cast<const FormatError*>(&e);
    int shown = 0;
    for (const Finding& f : format != nullptr ? format->findings.list : std::vector<Finding>()) {
        if (!f.is_error()) continue;
        const std::string place = f.entry.empty() ? "" : " " + f.entry + (f.pointer.empty() ? "" : "#" + f.pointer);
        out += (shown == 0 ? ": ERROR " : "; ERROR ") + f.code + place + ": " + f.message;
        if (++shown == 5) return out + "; ...";
    }
    return out;
}

}  // namespace mason::ui::host
