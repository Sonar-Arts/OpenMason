// Behaviour graphs checked and compiled, as operations.
#include "graph_kinds.hpp"
#include "graph_lua.hpp"
#include "lua_signatures.hpp"
#include "ops.hpp"

namespace mason::ui::author {

namespace {

Value value_of(const Port& p) {
    Object out{{"name", p.name}, {"type", word(p.type)}, {"optional", p.optional}, {"doc", p.doc}};
    if (p.default_value) out.emplace_back("defaultValue", *p.default_value);
    return out;
}

template <typename T, typename Fn>
Value list_of(const std::vector<T>& all, Fn&& fn) {
    Array out;
    for (const T& item : all) out.push_back(fn(item));
    return out;
}

Value ports_list(const std::vector<Port>& all) { return list_of(all, [](const Port& p) { return value_of(p); }); }

Value value_of(const LuaFunction& f) {
    return Object{{"module", f.module}, {"name", f.name}, {"global", f.global}, {"params", ports_list(f.params)}, {"returns", ports_list(f.returns)}, {"async", f.async}, {"doc", f.doc}, {"line", f.line}};
}

Value value_of(const PropSpec& p) {
    Object out{{"name", p.name}, {"kind", word(p.kind)}, {"required", p.required}, {"options", text_list(p.options)}, {"doc", p.doc}};
    if (p.default_value) out.emplace_back("defaultValue", *p.default_value);
    return out;
}

Value value_of(const NodeKind& k) {
    return Object{{"id", k.id}, {"version", k.version}, {"title", k.title}, {"category", k.category}, {"doc", k.doc},
                  {"props", list_of(k.props, [](const PropSpec& p) { return value_of(p); })}, {"isEvent", k.is_event()}};
}

Value source_map(const std::string& graph_id, std::string_view lua) {  // {graph, lines: [[function, node, kind, marker?]]}
    return Object{{"graph", graph_id}, {"lines", list_of(graph_source_map(lua), [](const SourceLine& l) {
        Array row;
        for (const std::string* s : {&l.function, &l.node, &l.kind}) row.push_back(*s);
        row.push_back(l.marker);
        return Value(std::move(row));
    })}};
}

Value value_of(const CompiledGraph& c) {
    Object out{{"graphId", c.graph_id}, {"sourceSha256", c.source_sha256}, {"compilerVersion", kGraphCompilerVersion}, {"debug", c.debug}, {"diagnostics", value_of(c.graph_id, c.diagnostics)}};
    if (!c.lua) return out;
    out.emplace_back("lua", *c.lua);
    out.emplace_back("sourceMap", source_map(c.graph_id, *c.lua));
    return out;
}

// {components: {id: archive}, scripts: {id: text}}
DocumentSource source_from(const Value& v) {
    return {[&v](const std::string& id) -> std::shared_ptr<const Archive> {
                const Value* all = v.field("components");
                const Value* found = all == nullptr ? nullptr : all->field(id);
                return found == nullptr || found->object() == nullptr ? nullptr : std::make_shared<const Archive>(archive_from(*found));
            },
            [&v](const std::string& id) -> std::optional<std::string> {
                const Value* all = v.field("scripts");
                const Value* found = all == nullptr ? nullptr : all->field(id);
                return found == nullptr || found->string() == nullptr ? std::nullopt : std::optional(*found->string());
            }};
}

Archive document_from(const Value& scene) {
    static const Value kNone;
    const Value* document = scene.field("document");
    return archive_from(document == nullptr ? kNone : *document);
}

}  // namespace

GraphScene::GraphScene(const Value& v) : document(document_from(v)), env(graph_environment(document, source_from(v))) {}

Value value_of(const Ports& p) { return Object{{"inputs", ports_list(p.inputs)}, {"outputs", ports_list(p.outputs)}}; }

Value value_of(const std::string& graph_id, const std::vector<GraphDiagnostic>& all) {
    static constexpr std::string_view kSeverities[] = {"ERROR", "WARNING", "INFO"};
    return list_of(all, [&](const GraphDiagnostic& d) {
        Array row;
        for (const std::string_view s : {kSeverities[static_cast<int>(d.severity)], d.code, std::string_view(graph_id), std::string_view(d.function), std::string_view(d.node),
                                         std::string_view(d.port), std::string_view(d.message)}) row.push_back(s);
        return Value(std::move(row));
    });
}

Graph graph_from(const Value& v) {
    RecordReader r(&v, {}, nullptr);
    return read_graph(r, {});
}

// A `scene` is what GraphScene reads.
void add_graph_ops(Ops& ops) {
    ops["graph_compiler"] = [](const Args&) -> Value { return Object{{"id", kGraphCompiler}, {"version", kGraphCompilerVersion}}; };
    ops["graph_kinds"] = [](const Args&) -> Value { return list_of(node_kinds(), [](const NodeKind& k) { return value_of(k); }); };
    ops["graph_assign"] = [](const Args&) -> Value {  // {type of an output: {type of an input: "DIRECT", "TO_STRING" or "NONE"}}
        static constexpr const char* kNames[] = {"NONE", "DIRECT", "TO_STRING"};
        Object out;
        for (int from = 0; from <= static_cast<int>(PortType::kObject); from++) {
            Object row;
            for (int to = 0; to <= static_cast<int>(PortType::kObject); to++) {
                row.emplace_back(word(static_cast<PortType>(to)), kNames[static_cast<int>(assign(static_cast<PortType>(from), static_cast<PortType>(to)))]);
            }
            out.emplace_back(word(static_cast<PortType>(from)), std::move(row));
        }
        return out;
    };
    ops["graph_environment"] = [](const Args& a) -> Value {  // scene
        const GraphScene scene(a.at(0));
        return Object{{"elements", list_of(scene.env.elements, [](const ElementInfo& e) { return Value(Object{{"path", e.path}, {"type", e.type}}); })},
                      {"luaFunctions", list_of(scene.env.functions, [](const LuaFunction& f) { return value_of(f); })}, {"modules", text_list(scene.env.modules)}};
    };
    ops["lua_signatures"] = [](const Args& a) -> Value { return list_of(lua_signatures(a.text(0), a.text(1)), [](const LuaFunction& f) { return value_of(f); }); };  // module, source

    ops["graph_ports"] = [](const Args& a) -> Value {  // scene, graph, function or "", its nodes -> [ports]
        const GraphScene scene(a.at(0));
        const Graph g = graph_from(a.at(1));
        KindContext ctx{scene.env, g};
        ctx.function = ctx.function_named(a.text(2));
        const Value nodes = Object{{"nodes", a.at(3)}};
        RecordReader r(&nodes, {}, nullptr);
        Object out;
        for (const GraphNode& n : read_graph_nodes(r)) {
            const NodeKind* kind = node_kind(n.kind);
            Ports ports;
            try {
                if (kind != nullptr) ports = kind->ports_of(ctx, n);
            } catch (const std::invalid_argument&) {  // it has none until that is mended
            }
            out.emplace_back(n.id, author::value_of(ports));
        }
        return out;
    };
    ops["graph_validate"] = [](const Args& a) -> Value {  // scene, graph
        const GraphScene scene(a.at(0));
        const Graph g = graph_from(a.at(1));
        return author::value_of(g.id, validate_graph(g, scene.env));
    };
    ops["graph_compile"] = [](const Args& a) -> Value {  // scene, graph, debug?
        const GraphScene scene(a.at(0));
        return value_of(compile_graph(graph_from(a.at(1)), scene.env, a.flag(2)));
    };
    ops["graph_source_sha256"] = [](const Args& a) -> Value { return graph_source_sha256(graph_from(a.at(0))); };
    ops["graph_inputs_sha256"] = [](const Args& a) -> Value {  // scene, graph
        const GraphScene scene(a.at(0));
        return graph_inputs_sha256(graph_from(a.at(1)), scene.env);
    };
    ops["graph_recorded_inputs"] = [](const Args& a) -> Value { return optional_text(recorded_inputs(a.text(0))); };  // compiled Lua
    ops["graph_derived"] = [](const Args& a) -> Value {  // scene -> as sbui_export takes them
        return list_of(derived_graphs(document_from(a.at(0)), source_from(a.at(0))), [](const DerivedInput& d) {
            return Value(Object{{"name", d.name}, {"kind", word(d.kind)}, {"source", d.source}, {"bytes", d.bytes.text()}, {"compiler", d.compiler}, {"compilerVersion", d.compiler_version}});
        });
    };
    ops["graph_script"] = [](const Args& a) -> Value {  // {graphId, sourceSha256, debug, lua}
        RecordReader r(&a.at(0), {}, nullptr);
        return graph_script({.graph_id = r.text("graphId"), .lua = r.optional_text("lua"), .source_sha256 = r.text("sourceSha256"), .debug = r.flag("debug", false)});
    };
    ops["graph_source_map"] = [](const Args& a) -> Value { return source_map(a.text(0), a.text(1)); };  // graph id, compiled Lua
}

}  // namespace mason::ui::author
