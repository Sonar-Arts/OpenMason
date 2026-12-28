#include "graph.hpp"

#include "graph_kinds.hpp"
#include "graph_lua.hpp"
#include "graph_plan.hpp"
#include "json.hpp"
#include "lua_signatures.hpp"
#include "vocabulary.hpp"

#include <algorithm>

namespace mason::ui::author {

namespace {

constexpr std::string_view kInputsHeader = "-- inputs sha256 ";
constexpr std::string_view kMarker = "-- @node ";

template <typename T>
const T* named(const std::vector<T>& items, std::string_view name, std::string T::* key) {
    const auto it = std::ranges::find(items, name, key);
    return it == items.end() ? nullptr : &*it;
}

std::string sha256(std::string text) { return Bytes(std::move(text)).sha256(); }

// Calls fn(line) for every line, the last one too when it is empty.
template <typename Fn>
void each_line(std::string_view text, Fn&& fn) {
    for (;;) {
        const std::size_t end = text.find('\n');
        fn(text.substr(0, end));
        if (end == std::string_view::npos) return;
        text.remove_prefix(end + 1);
    }
}

}  // namespace

// --- Ports ------------------------------------------------------------------------------------------------

Assign assign(PortType from, PortType to) {
    using enum PortType;
    if (from == kExec || to == kExec) return from == to ? Assign::kDirect : Assign::kNone;
    if (from == to || from == kAny || to == kAny || (to == kNumber && from == kInt)) return Assign::kDirect;
    if (to != kString) return Assign::kNone;
    return from == kColor || from == kAsset ? Assign::kDirect : from == kInt || from == kNumber || from == kBool ? Assign::kToText : Assign::kNone;
}

bool accepts_literal(PortType type, const Value& v) {
    if (type == PortType::kExec) return false;
    return type == PortType::kAny || accepts(static_cast<ValueType>(static_cast<int>(type) - static_cast<int>(PortType::kBool)), v);
}

const Port* Ports::input(std::string_view name) const { return named(inputs, name, &Port::name); }
const Port* Ports::output(std::string_view name) const { return named(outputs, name, &Port::name); }
bool Ports::runs() const { return std::ranges::any_of(inputs, &Port::is_exec); }
bool Ports::leads_on() const { return std::ranges::any_of(outputs, &Port::is_exec); }

// --- What a graph sees ------------------------------------------------------------------------------------

const ElementInfo* GraphEnvironment::element(std::string_view path) const {
    const auto it = by_path.find(path);
    return it == by_path.end() ? nullptr : &elements[it->second];
}

const LuaFunction* GraphEnvironment::function(std::string_view module, std::string_view name) const {
    const auto it = std::ranges::find_if(functions, [&](const LuaFunction& f) { return f.module == module && f.name == name; });
    return it == functions.end() ? nullptr : &*it;
}

GraphEnvironment graph_environment(const Archive& document, const DocumentSource& source) {
    static constexpr std::size_t kMaxDepth = 8;  // components in components
    GraphEnvironment env{&document};
    std::vector<std::string_view> open(1, document.manifest.document_id);  // the documents around; one never holds itself
    const auto walk = [&](const auto& self, const Node& root, const std::string& prefix) -> void {
        each_node(root, [&](const Node& n) {
            ElementInfo e{prefix + n.id, n.type};
            if (n.instance) e.component = source.find_component(n.instance->component);
            if (env.by_path.emplace(e.path, env.elements.size()).second) env.elements.push_back(e);
            if (e.component == nullptr || open.size() >= kMaxDepth || std::ranges::find(open, n.instance->component) != open.end()) return;
            open.push_back(n.instance->component);
            self(self, *e.component->document.root, e.path + "/");
            open.pop_back();
        });
    };
    if (document.document.root != nullptr) walk(walk, *document.document.root, "");

    const auto read = [&](const std::string& module, const std::string& lua) {
        for (LuaFunction& f : lua_signatures(module, lua)) env.functions.push_back(std::move(f));
    };
    const std::string& code = document.document.code_behind;
    if (is_dependency_ref(code)) read("", source.find_script(code).value_or(""));
    else if (const auto own = document.scripts.find(code); own != document.scripts.end()) read("", own->second);
    for (const auto& [id, lua] : document.scripts) {
        env.modules.push_back(id);
        if (id != code) read(id, lua);
    }
    for (const Dependency& d : document.dependencies.rows) {
        if (d.kind != DependencyKind::kScript) continue;
        if (std::ranges::find(env.modules, d.id) == env.modules.end()) env.modules.push_back(d.id);
        if (d.id != code) read(d.id, source.find_script(d.id).value_or(""));
    }
    return env;
}

// --- Checks and code --------------------------------------------------------------------------------------

std::string location(std::string_view graph_id, const GraphDiagnostic& d) {
    std::string out(graph_id);
    if (!d.function.empty() || !d.node.empty()) out += '#';
    if (!d.function.empty()) out.append("fn:").append(d.function).append(d.node.empty() ? "" : "/");
    out += d.node;
    return d.port.empty() ? out : out + "." + d.port;
}

std::string pointer(const Graph& g, const GraphDiagnostic& d) {
    std::string out;
    const std::vector<GraphNode>* nodes = &g.nodes;
    if (!d.function.empty()) {
        const GraphFunction* f = named(g.functions, d.function, &GraphFunction::id);
        if (f == nullptr) return {};
        out = "/functions/" + std::to_string(f - g.functions.data());
        nodes = &f->nodes;
    }
    const GraphNode* n = d.node.empty() ? nullptr : named(*nodes, d.node, &GraphNode::id);
    return n == nullptr ? out : out + "/nodes/" + std::to_string(n - nodes->data());
}

std::vector<GraphDiagnostic> validate_graph(const Graph& g, const GraphEnvironment& env) { return GraphPlan(g, env).diagnostics; }

void errors_first(std::vector<GraphDiagnostic>& all) { std::ranges::stable_sort(all, {}, &GraphDiagnostic::severity); }

CompiledGraph compile_graph(const Graph& g, const GraphEnvironment& env, bool debug) {
    const GraphPlan plan(g, env);
    CompiledGraph out{.graph_id = g.id, .source_sha256 = graph_source_sha256(g), .debug = debug, .diagnostics = plan.diagnostics};
    errors_first(out.diagnostics);
    if (!out.diagnostics.empty() && out.diagnostics.front().is_error()) return out;
    out.lua = "-- " + std::string(kGraphCompiler) + " " + std::string(kGraphCompilerVersion) + ": " + graph_entry(g.id) + ", source sha256 " + out.source_sha256
              + (debug ? " (debug build)" : "")
              + "\n-- Generated from the behavior graph, which stays canonical: never edit this chunk. \"-- @node\"\n"
                "-- lines map the code below them to graph nodes (errors, traces, breakpoints).\n"
              + std::string(kInputsHeader) + graph_inputs_sha256(g, env) + "\n" + graph_chunk(plan, debug);
    return out;
}

std::string graph_source_sha256(const Graph& g) { return sha256(write_json(write_graph(g))); }

std::string graph_inputs_sha256(const Graph& g, const GraphEnvironment& env) {
    std::string lines;
    const auto ports = [&](const auto& all, auto&& type, bool marks_optional) {
        for (const auto& p : all) {
            lines.append(p.name).append(":").append(type(p));
            if constexpr (requires { p.optional; }) if (marks_optional && p.optional) lines += '?';
            lines += ',';
        }
    };
    const auto signal = [&](const SignalDef* s) {
        if (s == nullptr) return void(lines += "missing");
        lines.append(s->name).append(" (");
        ports(s->args, [](const Param& p) { return word(p.type); }, false);
        lines += ')';
    };
    const auto function = [&](const LuaFunction* f) {
        if (f == nullptr) return void(lines += "missing");
        const auto type = [](const Port& p) { return word(p.type); };
        lines.append(f->module).append(".").append(f->name).append(f->global ? " global" : "").append(f->async ? " async" : "").append(" (");
        ports(f->params, type, true);
        lines += ") -> (";
        ports(f->returns, type, false);
        lines += ')';
    };
    const auto body = [&](const std::string& id, const std::vector<GraphNode>& nodes) {
        for (const GraphNode& n : nodes) {
            const bool calls = n.kind == kLuaCall, handles = n.kind == kOnSignal;
            if (!calls && !handles && n.kind != kEmitSignal) continue;
            lines.append(lines.empty() ? "" : "\n").append(id).append("/").append(n.id).append(" ");
            if (calls) function(called_lua(env, n));
            else signal(handles ? handled_signal(env, n) : signal_of(env.own_contract(), n));
        }
    };
    body("", g.nodes);
    for (const GraphFunction& f : g.functions) body(f.id, f.nodes);
    return sha256(std::move(lines));
}

std::string recorded_inputs(std::string_view lua) {
    std::string out;
    each_line(lua, [&](std::string_view line) {
        if (!out.empty() || !line.starts_with(kInputsHeader)) return;
        line = stripped(line.substr(kInputsHeader.size()));
        if (is_sha256(line)) out = line;
    });
    return out;
}

std::string derived_graph_name(std::string_view graph_id) { return "graphs/" + std::string(graph_id) + ".lua"; }

std::vector<DerivedInput> derived_graphs(const Archive& document, const DocumentSource& source) {
    const GraphEnvironment env = graph_environment(document, source);
    Findings findings;
    std::vector<DerivedInput> out;
    for (const auto& [id, g] : document.graphs) {
        CompiledGraph c = compile_graph(g, env, false);
        for (const GraphDiagnostic& d : c.diagnostics) {
            findings.list.push_back({d.severity, "GRAPH_INVALID", graph_entry(g.id), pointer(g, d), location(g.id, d) + ": " + std::string(d.code) + ": " + d.message});
        }
        if (c.lua) out.push_back({derived_graph_name(g.id), DerivedKind::kGraphLua, "graph:" + g.id, Bytes(std::move(*c.lua)), std::string(kGraphCompiler), std::string(kGraphCompilerVersion)});
    }
    findings.throw_if_errors("Behavior graphs have errors; fix them before exporting");
    return out;
}

std::string graph_script(const CompiledGraph& c) {
    if (!c.lua || c.debug) throw std::invalid_argument("only a release build of a valid graph converts to a script");
    std::string out = "-- Converted from graph " + c.graph_id + " (" + std::string(kGraphCompiler) + " " + std::string(kGraphCompilerVersion) + ", source sha256 " + c.source_sha256
                      + ").\n-- An ordinary module now: edit it freely; the graph no longer drives it. Call its hooks from\n"
                        "-- the code-behind: local g = require(\"<this module>\"); in on_open: g.bind(M) g.on_open().\n";
    bool header = true;  // "never edit" does not hold any more
    each_line(*c.lua, [&](std::string_view line) {
        header = header && line.starts_with("--");
        if (header) return;
        const std::string_view text = stripped(line);
        if (text == kChunkArguments) {
            out += "local script -- the code-behind module the graph's Lua calls used; set by G.bind\n";
            return;
        }
        if (text.starts_with(kMarker)) {
            const std::string_view whose = text.substr(kMarker.size());
            if (whose != "-") out.append(line.substr(0, line.find('-'))).append("-- node ").append(whose).append("\n");
            return;
        }
        if (text == "return G") out += "--- Hands this module the code-behind table its Lua calls go to.\nfunction G.bind(module) script = module end\n\n";
        out.append(line).append("\n");
    });
    if (out.ends_with("\n\n")) out.pop_back();
    return out;
}

std::vector<SourceLine> graph_source_map(std::string_view lua) {
    std::vector<SourceLine> out;
    SourceLine current;
    each_line(lua, [&](std::string_view line) {
        line = stripped(line);
        current.marker = line.starts_with(kMarker);
        if (current.marker) {
            line = stripped(line.substr(kMarker.size()));
            const std::size_t end = line.find_first_of(" \t\n\v\f\r");
            std::string_view where = line.substr(0, end);
            current = {.node = std::string(where), .kind = end == std::string_view::npos ? std::string() : std::string(stripped(line.substr(end))), .marker = true};
            const std::size_t slash = where.find('/');
            if (where == "-") current.node.clear();
            else if (where.starts_with("fn:") && slash != std::string_view::npos && slash > 3) current.function = where.substr(3, slash - 3), current.node = where.substr(slash + 1);
        }
        out.push_back(current);
    });
    return out;
}

}  // namespace mason::ui::author
