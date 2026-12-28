#include "archive.hpp"

#include <algorithm>
#include <charconv>
#include <tuple>

namespace mason::ui::author {

namespace {

constexpr double kMaxCoordinate = 1e7;
constexpr std::size_t kMaxDependencies = 4096;

template <typename T, typename Key>
std::vector<T> sorted(std::vector<T> items, Key key) {
    std::ranges::stable_sort(items, {}, key);
    return items;
}

enum class DocumentKind { kScreen, kComponent };

auto edge_key(const GraphEdge& e) { return std::tie(e.from_node, e.from_port, e.to_node, e.to_port); }

std::vector<GraphPort> read_ports(RecordReader& r, std::string_view key) {
    return r.list(key, [](RecordReader& p) {
        std::string type = p.required_text("type");
        if (type != "exec" && !from_word<ValueType>(type)) p.error("UNKNOWN_ENUM", "type", "'" + type + "' is not exec or a value type");
        return GraphPort{p.required_text("name"), std::move(type), p.unknown()};
    });
}

Value write_port(const GraphPort& p) { return RecordWriter().put("name", p.name).put("type", p.type).unknown(p.unknown).build(); }

}  // namespace

}  // namespace mason::ui::author

namespace mason::ui {
template <>
struct Words<author::DocumentKind> { static constexpr std::string_view names[] = {"screen", "component"}; };
}  // namespace mason::ui

namespace mason::ui::author {

std::optional<Version> parse_version(std::string_view text) {
    const auto part = [](std::string_view s, int& out) {
        if (s.empty() || s.size() > 4 || (s.size() > 1 && s[0] == '0')) return false;
        const auto r = std::from_chars(s.data(), s.data() + s.size(), out);
        return s[0] != '-' && r.ec == std::errc() && r.ptr == s.data() + s.size();
    };
    const std::size_t dot = text.find('.');
    Version v;
    if (dot == std::string_view::npos || !part(text.substr(0, dot), v.major) || !part(text.substr(dot + 1), v.minor)) return std::nullopt;
    return v;
}

const Dependency* Dependencies::find(std::string_view id) const {
    const auto it = std::ranges::lower_bound(rows, id, {}, [](const Dependency& d) -> std::string_view { return d.id; });
    return it == rows.end() || it->id != id ? nullptr : &*it;
}

bool edge_before(const GraphEdge& a, const GraphEdge& b) { return edge_key(a) < edge_key(b); }

// --- Manifest ---------------------------------------------------------------------------------------------

std::vector<HostRequirement> read_hosts(RecordReader& r, std::string_view key) {
    return sorted(r.list(key, [](RecordReader& h) {
        return HostRequirement{h.required_text("id"), h.required_int("version", 1, kMaxVersion), h.flag("optional", false), h.unknown()};
    }), &HostRequirement::id);
}

Value write_host(const HostRequirement& h, Form form) {
    return RecordWriter(form).put("id", h.id).put("version", h.version).put_unless("optional", h.optional, false).unknown(h.unknown).build();
}

Manifest read_manifest(RecordReader& r) {
    Manifest m;
    r.raw("format");
    m.schema = parse_version(r.required_text("schemaVersion")).value_or(Version());
    m.document_id = r.required_text("documentId");
    m.is_component = r.required_enum("kind", DocumentKind::kScreen) == DocumentKind::kComponent;
    m.display_name = r.text("displayName");
    m.ui_api = r.required_int("uiApi", 0, kMaxVersion);
    m.layout_semantics = r.required_text("layoutSemantics");
    m.features = sorted_unique(r.texts("requires"));
    m.host_apis = read_hosts(r, "hostApis");
    m.providers = read_hosts(r, "providers");
    m.unknown = r.unknown();
    return m;
}

Value write_manifest(const Manifest& m, Form form) {
    const auto host = [form](const HostRequirement& h) { return write_host(h, form); };
    RecordWriter w(form);
    if (form == Form::kCanonical) w.put("format", "omui");
    return w.put("schemaVersion", m.schema.text()).put("documentId", m.document_id)
        .put("kind", word(m.is_component ? DocumentKind::kComponent : DocumentKind::kScreen)).text("displayName", m.display_name)
        .put("uiApi", m.ui_api).put("layoutSemantics", m.layout_semantics).texts("requires", m.features)
        .list("hostApis", m.host_apis, host).list("providers", m.providers, host).unknown(m.unknown).build();
}

// --- Dependencies -----------------------------------------------------------------------------------------

Dependency read_dependency(RecordReader& r) {
    Dependency d;
    d.id = r.required_text("id");
    d.kind = r.required_enum("kind", DependencyKind::kImage);
    d.version = r.optional_text("version");
    d.sha256 = r.required_text("sha256");
    d.size = r.optional_long("size", 0, 0);
    d.mode = r.required_enum("mode", DependencyMode::kShared);
    d.entry = r.optional_text("entry");
    d.source_hint = r.optional_text("sourceHint");
    d.requires_ids = sorted_unique(r.texts("requires"));
    d.optional = r.flag("optional", false);
    d.fallback = r.optional_text("fallback");
    d.license = r.optional_text("license");
    d.unknown = r.unknown();
    return d;
}

Value write_dependency(const Dependency& d, Form form) {
    return RecordWriter(form).put("id", d.id).put("kind", word(d.kind)).text("version", d.version).put("sha256", d.sha256)
        .put_unless("size", static_cast<double>(d.size), 0.0).put("mode", word(d.mode)).text("entry", d.entry).text("sourceHint", d.source_hint)
        .texts("requires", d.requires_ids).put_unless("optional", d.optional, false).text("fallback", d.fallback).text("license", d.license)
        .unknown(d.unknown).build();
}

Dependencies read_dependencies(RecordReader& r) {
    Dependencies out;
    std::vector<RecordReader> rows = r.records("dependencies");
    if (r.reports() && rows.size() > kMaxDependencies) {
        r.error("LIMIT_EXCEEDED", "dependencies", "More than " + std::to_string(kMaxDependencies) + " rows");
        rows.clear();
    }
    for (RecordReader& row : rows) out.rows.push_back(read_dependency(row));
    out.rows = sorted(std::move(out.rows), &Dependency::id);
    out.unknown = r.unknown();
    return out;
}

Value write_dependencies(const Dependencies& d, Form form) {
    return RecordWriter(form).list("dependencies", d.rows, [form](const Dependency& row) { return write_dependency(row, form); }).unknown(d.unknown).build();
}

// --- Graphs -----------------------------------------------------------------------------------------------

std::vector<GraphNode> read_graph_nodes(RecordReader& r) {
    return sorted(r.list("nodes", [](RecordReader& n) {
        return GraphNode{n.required_text("id"), n.required_text("kind"), n.optional_int("kindVersion", 1, 1, kMaxVersion),
                         n.optional_number("x", 0, -kMaxCoordinate, kMaxCoordinate), n.optional_number("y", 0, -kMaxCoordinate, kMaxCoordinate),
                         n.free_map("inputs"), n.free_map("props"), n.unknown()};
    }), &GraphNode::id);
}

std::vector<GraphEdge> read_graph_edges(RecordReader& r) {
    std::vector<GraphEdge> out = r.list("edges", [](RecordReader& e) {
        return GraphEdge{e.required_text("fromNode"), e.required_text("fromPort"), e.required_text("toNode"), e.required_text("toPort"), e.unknown()};
    });
    std::ranges::stable_sort(out, edge_before);
    return out;
}

Graph read_graph(RecordReader& r, const Limits& limits, const std::string* id) {
    Graph g;
    g.id = read_part_id(r, "Graph", id);
    g.variables = sorted(r.list("variables", read_param), &Param::name);
    g.nodes = read_graph_nodes(r);
    g.edges = read_graph_edges(r);
    std::size_t total = g.nodes.size();
    g.functions = sorted(r.list("functions", [&](RecordReader& f) {
        GraphFunction out;
        out.nodes = read_graph_nodes(f);
        total += out.nodes.size();
        out.id = f.required_text("id");
        out.inputs = read_ports(f, "inputs");
        out.outputs = read_ports(f, "outputs");
        out.edges = read_graph_edges(f);
        out.unknown = f.unknown();
        return out;
    }), &GraphFunction::id);
    if (static_cast<int64_t>(total) > limits.graph_nodes) {
        r.error("LIMIT_EXCEEDED", {}, "Graph has " + std::to_string(total) + " nodes (limit " + std::to_string(limits.graph_nodes) + ")");
    }
    g.unknown = r.unknown();
    return g;
}

Value write_graph_node(const GraphNode& n, Form form) {
    return RecordWriter(form).put("id", n.id).put("kind", n.kind).put_unless("kindVersion", n.kind_version, 1).put_unless("x", n.x, 0.0)
        .put_unless("y", n.y, 0.0).map("inputs", n.inputs).map("props", n.props).unknown(n.unknown).build();
}

Value write_graph_edge(const GraphEdge& e, Form form) {
    return RecordWriter(form).put("fromNode", e.from_node).put("fromPort", e.from_port).put("toNode", e.to_node).put("toPort", e.to_port)
        .unknown(e.unknown).build();
}

Value write_graph(const Graph& g, Form form) {
    const auto node = [form](const GraphNode& n) { return write_graph_node(n, form); };
    const auto edge = [form](const GraphEdge& e) { return write_graph_edge(e, form); };
    return RecordWriter(form).put("id", g.id).list("variables", g.variables, [form](const Param& v) { return write_param(v, form); })
        .list("nodes", g.nodes, node).list("edges", g.edges, edge)
        .list("functions", g.functions, [&](const GraphFunction& f) {
            return RecordWriter(form).put("id", f.id).list("inputs", f.inputs, write_port).list("outputs", f.outputs, write_port)
                .list("nodes", f.nodes, node).list("edges", f.edges, edge).unknown(f.unknown).build();
        })
        .unknown(g.unknown).build();
}

// --- The whole --------------------------------------------------------------------------------------------

Value value_of(const ByteMap& m) {
    Object out;
    for (const auto& [name, bytes] : m) out.emplace_back(name, bytes.text());
    return out;
}

ByteMap bytes_from(const Value* v) {
    ByteMap out;
    if (const Object* o = v == nullptr ? nullptr : v->object()) for (const Field& f : *o) if (f.second.string() != nullptr) out.emplace(f.first, *f.second.string());
    return out;
}

Archive archive_from(const Value& v) {
    const auto part = [](const Value* value, auto&& read) {
        static const Value kEmpty = Object{};
        RecordReader r(value == nullptr || value->object() == nullptr ? &kEmpty : value, {}, nullptr);
        return read(r);
    };
    const auto parts = [&](std::string_view key, auto& into, auto&& read) {
        const Value* all = v.field(key);
        if (const Object* o = all == nullptr ? nullptr : all->object()) for (const Field& f : *o) into.emplace(f.first, part(&f.second, read));
    };
    Archive a;
    a.manifest = part(v.field("manifest"), read_manifest);
    a.document = part(v.field("document"), [](RecordReader& r) { return read_content(r, {}); });
    parts("styles", a.styles, [](RecordReader& r) { return read_sheet(r); });
    parts("graphs", a.graphs, [](RecordReader& r) { return read_graph(r, {}); });
    parts("animations", a.animations, [](RecordReader& r) { return read_clip(r); });
    parts("stateMachines", a.state_machines, [](RecordReader& r) { return read_state_machine(r); });
    if (const Value* s = v.field("scripts"); s != nullptr && s->object() != nullptr) for (const Field& f : *s->object()) if (f.second.string() != nullptr) a.scripts[f.first] = *f.second.string();
    a.dependencies = part(v.field("dependencies"), read_dependencies);
    a.assets = bytes_from(v.field("assets"));
    a.editor = bytes_from(v.field("editor"));
    a.extra = bytes_from(v.field("extraEntries"));
    return a;
}

Value value_of(const Archive& a) {
    const auto parts = [](const auto& map, auto&& write) {
        Object out;
        for (const auto& [id, p] : map) out.emplace_back(id, write(p, Form::kFull));
        return out;
    };
    Object scripts;
    for (const auto& [id, source] : a.scripts) scripts.emplace_back(id, source);
    return Object{{"manifest", write_manifest(a.manifest, Form::kFull)}, {"document", write_content(a.document, Form::kFull)},
                  {"styles", parts(a.styles, write_sheet)}, {"graphs", parts(a.graphs, write_graph)}, {"animations", parts(a.animations, write_clip)},
                  {"stateMachines", parts(a.state_machines, write_state_machine)}, {"scripts", std::move(scripts)},
                  {"dependencies", write_dependencies(a.dependencies, Form::kFull)}, {"assets", value_of(a.assets)}, {"editor", value_of(a.editor)},
                  {"extraEntries", value_of(a.extra)}};
}

}  // namespace mason::ui::author
