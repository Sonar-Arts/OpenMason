// Internals of the script runtime (script*.cpp): one Lua environment and what it holds on the document and the host.
#pragma once

#include "script.hpp"
#include "script_lua.hpp"

#include <algorithm>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace mason::ui {

// The dispatcher's operations, as in prelude.lua.
enum ScriptOp {
    kLoad = 1, kOpen, kClose, kUpdate, kInput, kEvent, kSettle, kCancelAll, kConvert, kWatch, kAnimationEvent, kDropHandler, kSignal,
    kReload, kGraphLoad, kGraphHook,
};

// A module that cannot run.
struct ModuleError : std::runtime_error {
    ModuleError(ScriptCode error_code, const std::string& message) : std::runtime_error(message), code(error_code) {}
    ScriptCode code;
};

// Failures the binder and the event dispatch report read as they always did: with the exception's Java name.
inline constexpr const char* kIllegalState = "java.lang.IllegalStateException: ";
inline constexpr const char* kIllegalArgument = "java.lang.IllegalArgumentException: ";

inline Value token_value(int64_t token) { return static_cast<double>(token); }
inline const char* state_name(const DataState& s) {
    static constexpr const char* kNames[] = {"ready", "loading", "missing", "failed"};
    return kNames[static_cast<std::size_t>(s.kind)];
}

// Events as scripts see them (script_events.cpp).
std::optional<EventType> event_named(std::string_view name);
std::string event_names();
Value event_value(const Event& e, float scale);
void apply_flags(Event& e, int flags);  // what the handler set through the event's methods

struct ScriptRuntime::Canvas {
    std::string key;
    std::vector<float> data = {};  // draw commands, written in place by the script
    int buffer = 0;
    std::vector<std::string> strings = {}, textures = {};
};

struct ScriptRuntime::Graph {
    std::string id, chunk;
    int index = 0;  // its slot in Lua
    std::optional<std::string> lua = {};
    std::vector<std::string> nodes = {};  // which node each line comes from; empty: none
    bool loaded = false, has_open = false, has_update = false, has_close = false;
};

struct ScriptRuntime::Context {
    struct Handler {
        std::string key;
        EventType type;
        int registration;
    };

    ScriptRuntime* runtime;  // null once that closed: listeners and converters may outlive it
    const int id;
    const std::string scope_key;  // empty: the screen, which sees everything; else a component instance, its subtree
    const std::string root_key;
    std::shared_ptr<const Document> document;
    const Animator::Owner owner;

    std::vector<Graph> graphs = {};
    int environment = 0;
    bool created = false;  // its Lua side exists; graphs may run although the module failed
    bool loaded = false;   // the module did, or there is none
    bool closed = false;
    bool has_open = false, has_close = false, has_input = false, script_update = false, has_update = false;
    std::optional<std::string> source = {};  // the last version that ran

    std::map<int, Handler> handlers = {};
    std::set<int> signals = {};
    std::map<int, WatchPtr> watches = {};
    std::map<std::string, std::shared_ptr<const Converter>, std::less<>> converters = {};
    std::set<std::string, std::less<>> disabled_converters = {};
    std::map<std::string, std::shared_ptr<Canvas>, std::less<>> canvases = {};
    std::set<int64_t> live = {};        // handles that did not settle
    std::set<int64_t> animations = {};  // it started: only these it may stop, seek or speed up
    std::vector<int> input_hooks = {};

    bool screen() const { return scope_key.empty(); }
    const std::string& module() const { return document->code_behind; }
    bool in_scope(std::string_view key) const {
        return screen() || (key.starts_with(scope_key) && (key.size() == scope_key.size() || key[scope_key.size()] == '/'));
    }
    std::string key_of(const std::string& path) const { return screen() ? path : path.empty() ? scope_key : scope_key + "/" + path; }
    std::string at_instance(const std::string& what) const { return screen() ? what : what + "@" + scope_key; }
    // How diagnostics and the console call it: its module, else its first graph.
    std::string label() const {
        return !module().empty() ? chunk_of(module()) : graphs.empty() ? document->id : graphs.front().chunk;
    }
    static std::string chunk_of(const std::string& module) { return module.contains(':') ? module : module + ".lua"; }

    void refresh_update() {
        has_update = script_update || std::ranges::any_of(graphs, [](const Graph& g) { return g.loaded && g.has_update; });
    }
};

}  // namespace mason::ui
