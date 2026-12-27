// Compiled behaviour graphs in their document's environment, the way from a Lua line back to its node, and the debugger.
#include "fields.hpp"
#include "script_context.hpp"

#include <algorithm>
#include <charconv>
#include <iterator>
#include <utility>

namespace mason::ui {

namespace {

constexpr std::string_view kChunkSuffix = ".graph.lua";
constexpr std::string_view kNodeMarker = "-- @node ";
constexpr std::string_view kSpace = " \t\n\v\f\r";

std::string_view first_word(std::string_view s) {
    const std::size_t from = std::min(s.find_first_not_of(kSpace), s.size());
    return s.substr(from, s.find_first_of(kSpace, from) - from);
}

// The compiler marks where a node's code begins with "-- @node <node> <kind>", "-" for none.
std::vector<std::string> nodes_by_line(const std::string& graph, std::string_view lua) {
    std::vector<std::string> out;
    std::string current;
    for (std::size_t at = 0; at <= lua.size();) {
        const std::size_t end = std::min(lua.find('\n', at), lua.size());
        std::string_view line = lua.substr(at, end - at);
        line.remove_prefix(std::min(line.find_first_not_of(kSpace), line.size()));
        if (line.starts_with(kNodeMarker)) {
            const std::string_view node = first_word(line.substr(kNodeMarker.size()));
            current = node == "-" ? std::string() : graph + "#" + std::string(node);
        }
        out.push_back(current);
        at = end + 1;
    }
    return out;
}

}  // namespace

// --- Loading ------------------------------------------------------------------------------------------------------

std::vector<ScriptRuntime::Graph> ScriptRuntime::compiled_graphs(Context& c) {
    std::vector<Graph> out;
    if (!c.document->has_graphs || !host_.graphs) return out;
    const Value answer = host_.graphs(*c.document);
    if (answer.array() == nullptr) return out;
    for (const Value& v : *answer.array()) {
        Graph g{text(v, "id"), text(v, "id") + std::string(kChunkSuffix), static_cast<int>(out.size()) + 1};
        list_of(v, "problems", [&](const Value& p) {
            const std::string severity = text(p, "severity"), message = text(p, "message");
            if (severity == "info") report(Severity::kInfo, ScriptCode::kGraphInvalid, &c, "", message);
            else record(&c, {severity == "warning" ? Severity::kWarning : Severity::kError, ScriptCode::kGraphInvalid, g.chunk, 0, "", message, text(p, "node")});
            return 0;
        });
        if (const Value* lua = v.field("lua"); lua != nullptr && lua->string() != nullptr) {
            g.lua = *lua->string();
        } else if (const auto old = std::ranges::find_if(c.graphs, [&](const Graph& p) { return p.id == g.id && p.lua; }); old != c.graphs.end()) {
            g.lua = old->lua;
            report(Severity::kWarning, ScriptCode::kGraphInvalid, &c, "", "graph " + g.id + " has errors; the previous version keeps running");
        }
        if (g.lua) g.nodes = nodes_by_line(g.id, *g.lua);
        out.push_back(std::move(g));
    }
    return out;
}

// After the module, so that graphs see it as `script`. Those from before go.
void ScriptRuntime::load_graphs(Context& c) {
    std::vector<Graph> graphs = compiled_graphs(c);
    if (!c.created) return;
    if (!c.graphs.empty()) dispatch(c, LuaValues(c.id, kGraphLoad, 0, Value()), "graphs", false);
    c.graphs = std::move(graphs);
    for (Graph& g : c.graphs) {
        if (!g.lua) continue;
        const auto hooks = dispatch(c, LuaValues(c.id, kGraphLoad, g.index, Object{{"id", g.id}, {"src", *g.lua}, {"chunk", g.chunk}, {"debug", options_.graph_debug}}),
                                    "graph-load:" + std::to_string(g.index), false);
        if (!hooks || hooks->object() == nullptr) continue;
        const auto has = [&](const char* hook) { const Value* f = hooks->field(hook); return f != nullptr && f->is_true(); };
        g.loaded = true;
        g.has_open = has("on_open");
        g.has_update = has("update");
        g.has_close = has("on_close");
    }
    c.refresh_update();
}

void ScriptRuntime::run_graph_hook(Context& c, const Graph& g, const char* hook) {
    const bool opens = std::string_view(hook) == "on_open";
    dispatch(c, LuaValues(c.id, kGraphHook, g.index, hook), (opens ? "graph-open:" : "graph-close:") + std::to_string(g.index), opens);
}

void ScriptRuntime::open_graphs(Context& c) {
    for (const Graph& g : c.graphs) if (g.loaded && g.has_open && !c.closed) run_graph_hook(c, g, "on_open");
}

// The first "<id>.graph.lua:<line>" whose line belongs to a node. A Lua function a graph called fails in its own chunk;
// the frame below it names the node that called.
std::string ScriptRuntime::graph_node_at(const Context& c, std::string_view text) const {
    if (c.graphs.empty()) return {};
    for (std::size_t at = 0; (at = text.find(kChunkSuffix, at)) != std::string_view::npos;) {
        const std::size_t end = at + kChunkSuffix.size();
        const std::size_t before = text.substr(0, at).find_last_of(" \t\n\v\f\r:'\"");
        const std::string_view chunk = text.substr(before == std::string_view::npos ? 0 : before + 1, end - (before == std::string_view::npos ? 0 : before + 1));
        at = end;
        if (end == text.size() || text[end] != ':' || chunk.size() == kChunkSuffix.size()) continue;
        std::size_t line = 0;
        const char* digits = text.data() + end + 1;
        if (std::from_chars(digits, text.data() + text.size(), line).ec != std::errc()) continue;
        const auto g = std::ranges::find(c.graphs, chunk, &Graph::chunk);
        if (g != c.graphs.end() && line >= 1 && line <= g->nodes.size() && !g->nodes[line - 1].empty()) return g->nodes[line - 1];
    }
    return {};
}

// --- The debugger ---------------------------------------------------------------------------------------------------

bool GraphDebugger::resume(int64_t token) {
    if (paused_.erase(token) == 0) return false;
    runtime_.settle_paused(contexts_.extract(token).mapped(), token);
    return true;
}

void GraphDebugger::resume_all() {
    while (!paused_.empty()) resume(paused_.begin()->first);
}

void GraphDebugger::clear_history() {
    hits.clear();
    values.clear();
    trace.clear();
}

}  // namespace mason::ui
