// What went wrong, and what scripts print.
#include "script_context.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <iterator>
#include <utility>

namespace mason::ui {

namespace {

constexpr std::size_t kDiagnostics = 200, kConsoleEntries = 500;

// Reads "chunk:12:" at the start of a Lua message.
std::optional<std::pair<std::string, int>> location_of(std::string_view message) {
    const std::size_t colon = message.find(':');
    if (colon == 0 || colon == std::string_view::npos || std::string_view(" \t\n\v\f\r").contains(message[0])) return std::nullopt;
    if (message.substr(0, colon).contains('\n')) return std::nullopt;
    int line = 0;
    const char *first = message.data() + colon + 1, *last = message.data() + message.size();
    const auto [end, error] = std::from_chars(first, last, line);
    if (error != std::errc() || *first == '-' || end == last || *end != ':') return std::nullopt;
    return std::pair(std::string(message.substr(0, colon)), line);
}

std::string severity_name(Diagnostic::Severity s) {
    return s == Diagnostic::Severity::kError ? "ERROR" : s == Diagnostic::Severity::kWarning ? "WARNING" : "INFO";
}

}  // namespace

std::string_view name(ScriptCode code) {
    static constexpr std::array<std::string_view, 14> kNames{"UNAVAILABLE", "API_VERSION", "SYNTAX", "RUNTIME", "DEADLINE", "MEMORY", "BUDGET",
        "HANDLER_DISABLED", "MODULE_NOT_FOUND", "UNDECLARED_MODULE", "BINARY_SCRIPT", "UNKNOWN_API", "TASK_CANCELLED", "GRAPH_INVALID"};
    return kNames[static_cast<std::size_t>(code)];
}

std::string ScriptDiagnostic::text() const {
    const std::string where = line > 0 ? chunk + ":" + std::to_string(line) : chunk;
    std::string headline = message.substr(0, message.find('\n'));
    if (line > 0 && headline.starts_with(where + ": ")) headline.erase(0, where.size() + 2);
    std::string out = severity_name(severity) + " " + std::string(name(code));
    if (!where.empty()) out += " " + where;
    if (!node.empty()) out += " (node " + node + ")";
    if (!element.empty()) out += " [" + element + "]";
    return out + ": " + headline;
}

void ScriptRuntime::report(Severity severity, ScriptCode code, const Context* c, const std::string& element, const std::string& message) {
    ScriptDiagnostic d{severity, code, c == nullptr ? std::string() : c->label(), 0, element, message, {}};
    if (auto at = location_of(message)) std::tie(d.chunk, d.line) = std::move(*at);
    if (c != nullptr) d.node = graph_node_at(*c, message);
    record(c, std::move(d));
}

void ScriptRuntime::record(const Context* c, ScriptDiagnostic d) {
    print(d.severity, c == nullptr ? "runtime" : c->at_instance(c->label()),
          std::string(name(d.code)) + (d.node.empty() ? "" : " at " + d.node) + ": " + d.message);
    if (d.severity != Severity::kInfo) {
        const std::string text = d.text();
        session_.ui.report({d.severity, "SCRIPT_ERROR", d.element, text});
        if (host_.log) host_.log(d.severity, text);
    }
    diagnostics_.push_back(std::move(d));
    if (diagnostics_.size() > kDiagnostics) diagnostics_.pop_front();
}

void ScriptRuntime::print(Severity level, std::string source, std::string message) {
    if (console_.size() == kConsoleEntries) console_.pop_front();
    console_.push_back({time_, level, std::move(source), std::move(message)});
    console_revision_++;
}

void ScriptRuntime::clear_console() {
    console_.clear();
    console_revision_++;
}

}  // namespace mason::ui
