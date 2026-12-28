#include "graph_editor.hpp"

#include "input.hpp"
#include "json.hpp"
#include "lua_signatures.hpp"
#include "style.hpp"
#include "text_edit.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>

namespace mason::ui::author {

namespace {

constexpr double kMaxCoordinate = 1e7;
constexpr double kColumn = 280, kRow = 150;  // of an arranged graph
constexpr std::size_t kMaxIdStem = 56;       // so that a number still fits behind it
const std::string kClip = "omui-graph-clip";

double snapped(double v) { return std::clamp(std::nearbyint(v), -kMaxCoordinate, kMaxCoordinate) + 0.0; }
void put(GraphNode& n, double x, double y) { n.x = snapped(x), n.y = snapped(y); }

template <typename T>
auto find_id(std::vector<T>& all, std::string_view id) { return std::ranges::find(all, id, &T::id); }

template <typename T>
bool has_id(const std::vector<T>& all, std::string_view id) { return std::ranges::find(all, id, &T::id) != all.end(); }

std::string counted(std::string_view what, std::size_t n) { return std::string(what) + " " + std::to_string(n) + (n == 1 ? " node" : " nodes"); }

// `stem`, or with the first number behind it that is free.
std::string free_id(const std::string& wanted, const std::string& stem, const GraphEditor::Ids& used) {
    std::string id = wanted;
    for (int i = 2; used.contains(id); i++) id = stem + "_" + std::to_string(i);
    return id;
}

GraphEditor::Ids ids_of(const std::vector<GraphNode>& nodes) {
    GraphEditor::Ids out;
    for (const GraphNode& n : nodes) out.insert(n.id);
    return out;
}

// What a new node is called: after the function it calls, or its kind.
std::string id_hint(std::string_view kind, const GraphNode& n) {
    std::string hint(text_or(n, "function"));
    if (hint.empty()) {
        kind.remove_prefix(kind.find(':') + 1);  // all of it when there is none
        hint = kind.substr(kind.rfind('.') + 1);
        std::ranges::replace(hint, '-', '_');
    }
    std::string out;
    for (const char c : hint) {
        if ((static_cast<unsigned char>(c) & 0xC0) == 0x80) continue;
        out += is_lua_identifier(std::string("_") + c) || c == '-' ? c : '_';
    }
    if (out.empty() || !is_lua_identifier(out.substr(0, 1))) out = "n_" + out;
    return out.substr(0, kMaxIdStem);
}

std::string lower(std::string_view s) {
    std::string out(s);
    std::ranges::transform(out, out.begin(), [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; });
    return out;
}

bool matches(const PaletteEntry& e, std::string_view query) {  // every word, anywhere
    const std::string text = lower(e.title + " " + e.category + " " + e.kind + " " + e.doc);
    for (query = stripped(query); !query.empty(); query = stripped(query)) {
        const std::string_view word = query.substr(0, query.find_first_of(" \t\n\v\f\r"));
        if (!text.contains(word)) return false;
        query.remove_prefix(word.size());
    }
    return true;
}

int rank(const PaletteEntry& e, std::string_view query) {
    const std::string title = lower(e.title);
    return title.starts_with(query) ? 0 : title.contains(query) ? 1 : 2;
}

}  // namespace

// --- Annotations ------------------------------------------------------------------------------------------

std::string layout_entry(std::string_view graph_id) { return "editor/graphs/" + std::string(graph_id) + ".layout.json"; }

GraphLayout read_layout(std::string_view json) {
    GraphLayout out;
    Findings ignored;
    const std::optional<Value> root = parse_json(json, "layout", ignored);
    if (!root) return out;
    const auto text = [](const Value& v, std::string_view key) { return v.field(key) == nullptr || v.field(key)->string() == nullptr ? std::string() : *v.field(key)->string(); };
    const auto number = [](const Value& v, std::string_view key) { return v.field(key) == nullptr || v.field(key)->number() == nullptr ? 0.0 : *v.field(key)->number(); };
    const auto each = [&](const Value& of, std::string_view key, auto&& fn) {
        if (const Value* all = of.field(key); all != nullptr && all->array() != nullptr) for (const Value& v : *all->array()) fn(v);
    };
    const auto named = [](const Value& v) { return v.field("id") != nullptr && v.field("id")->string() != nullptr; };
    each(*root, "comments", [&](const Value& c) {
        if (named(c)) out.comments.push_back({text(c, "id"), text(c, "function"), number(c, "x"), number(c, "y"), number(c, "width"), number(c, "height"), text(c, "text"), text(c, "color")});
    });
    each(*root, "groups", [&](const Value& g) {
        if (!named(g)) return;
        std::vector<std::string> nodes;
        each(g, "nodes", [&](const Value& n) { if (n.string() != nullptr) nodes.push_back(*n.string()); });
        out.groups.push_back({text(g, "id"), text(g, "function"), text(g, "title"), std::move(nodes), text(g, "color")});
    });
    return out;
}

Value value_of(const GraphLayout& l) {
    Array comments, groups;
    for (const GraphComment& c : l.comments) {
        comments.push_back(Object{{"color", c.color}, {"function", c.function}, {"height", c.height}, {"id", c.id}, {"text", c.text}, {"width", c.width}, {"x", c.x}, {"y", c.y}});
    }
    for (const GraphGroup& g : l.groups) {
        Array nodes;
        for (const std::string& n : g.nodes) nodes.push_back(n);
        groups.push_back(Object{{"color", g.color}, {"function", g.function}, {"id", g.id}, {"nodes", std::move(nodes)}, {"title", g.title}});
    }
    return Object{{"comments", std::move(comments)}, {"groups", std::move(groups)}};
}

std::string write_layout(const GraphLayout& l) { return write_json(value_of(l)); }

// --- The graph --------------------------------------------------------------------------------------------

GraphEditor::Part GraphEditor::part(std::string_view body) {
    if (body.empty()) return {graph.nodes, graph.edges};
    const auto f = find_id(graph.functions, body);
    if (f == graph.functions.end()) throw std::invalid_argument("graph " + graph.id + " has no function " + std::string(body));
    return {f->nodes, f->edges};
}

const GraphFunction* GraphEditor::function(std::string_view body) const {
    const auto f = std::ranges::find(graph.functions, body, &GraphFunction::id);
    return f == graph.functions.end() ? nullptr : &*f;
}

Ports GraphEditor::ports(std::string_view body, std::string_view node) const {
    const auto n = std::ranges::find(nodes(body), node, &GraphNode::id);
    const NodeKind* kind = n == nodes(body).end() ? nullptr : node_kind(n->kind);
    if (kind == nullptr) return {};
    try {
        return kind->ports_of({*env_, graph, function(body)}, *n);
    } catch (const std::invalid_argument&) {
        return {};
    }
}

void GraphEditor::done(std::string what) {
    label = std::move(what);
    const auto sort = [](std::vector<GraphNode>& nodes, std::vector<GraphEdge>& edges) {
        std::ranges::stable_sort(nodes, {}, &GraphNode::id);
        std::ranges::stable_sort(edges, edge_before);
    };
    sort(graph.nodes, graph.edges);
    for (GraphFunction& f : graph.functions) sort(f.nodes, f.edges);
    std::ranges::stable_sort(graph.functions, {}, &GraphFunction::id);
    std::ranges::stable_sort(graph.variables, {}, &Param::name);
}

// --- Nodes ------------------------------------------------------------------------------------------------

std::string GraphEditor::add_node(std::string_view body, const std::string& kind, const ValueMap& props, double x, double y) {
    const NodeKind* k = node_kind(kind);
    GraphNode n;
    n.kind = kind;
    n.props = props;
    if (k != nullptr) {
        n.kind_version = k->version;
        for (const PropSpec& p : k->props) if (p.default_value) n.props.emplace(p.name, *p.default_value);
    }
    put(n, x, y);
    const std::string stem = id_hint(kind, n);
    n.id = free_id(stem, stem, ids_of(nodes(body)));
    std::string id = n.id;
    part(body).nodes.push_back(std::move(n));
    done("Add " + (k == nullptr ? kind : std::string(k->title)));
    return id;
}

void GraphEditor::remove_nodes(std::string_view body, const Ids& ids) {
    if (ids.empty()) return;
    const Part p = part(body);
    std::erase_if(p.nodes, [&](const GraphNode& n) { return ids.contains(n.id); });
    std::erase_if(p.edges, [&](const GraphEdge& e) { return ids.contains(e.from_node) || ids.contains(e.to_node); });
    std::erase_if(layout.groups, [&](GraphGroup& g) {
        if (g.function != body) return false;
        std::erase_if(g.nodes, [&](const std::string& n) { return ids.contains(n); });
        return g.nodes.empty();
    });
    annotation_done(counted("Delete", ids.size()));
}

void GraphEditor::move_nodes(std::string_view body, const Ids& ids, double dx, double dy) {
    for (GraphNode& n : part(body).nodes) if (ids.contains(n.id)) put(n, n.x + dx, n.y + dy);
    done("Move");
}

void GraphEditor::place_node(std::string_view body, std::string_view id, double x, double y) {
    for (GraphNode& n : part(body).nodes) if (n.id == id) put(n, x, y);
    done("Move");
}

template <typename Fn>
void GraphEditor::update_node(std::string_view body, std::string_view id, std::string what, Fn&& fn) {
    const Part p = part(body);
    if (!has_id(p.nodes, id)) throw std::invalid_argument("no node " + std::string(id));
    for (GraphNode& n : p.nodes) if (n.id == id) fn(n);
    done(std::move(what));
}

namespace {

void set(ValueMap& in, const std::string& name, const std::optional<Value>& value) {
    if (value) in.insert_or_assign(name, canonical(*value));
    else in.erase(name);
}

}  // namespace

void GraphEditor::set_prop(std::string_view body, std::string_view id, const std::string& name, const std::optional<Value>& value) {
    update_node(body, id, "Set " + name, [&](GraphNode& n) { set(n.props, name, value); });
}

void GraphEditor::set_input(std::string_view body, std::string_view id, const std::string& port, const std::optional<Value>& value) {
    update_node(body, id, "Set " + port, [&](GraphNode& n) { set(n.inputs, port, value); });
}

void GraphEditor::arrange(std::string_view body) {
    std::vector<GraphNode>& all = part(body).nodes;
    std::map<std::string_view, Ports> ports_of;
    for (const GraphNode& n : all) ports_of.emplace(n.id, ports(body, n.id));
    std::map<std::string_view, std::vector<std::string_view>> next, readers;
    for (const GraphEdge& e : edges(body)) {
        const auto from = ports_of.find(e.from_node);
        const Port* out = from == ports_of.end() ? nullptr : from->second.output(e.from_port);
        (out != nullptr && out->is_exec() ? next : readers)[e.from_node].push_back(e.to_node);
    }
    struct Place { double x, y; };
    std::map<std::string_view, Place> places;
    double band = 0;
    for (const GraphNode& entry : all) {
        const NodeKind* kind = node_kind(entry.kind);
        const Ports& p = ports_of.at(entry.id);
        const bool starts = (kind != nullptr && (kind->is_event() || entry.kind == kEntryNode)) || (!p.runs() && p.leads_on());
        if (!starts || places.contains(entry.id)) continue;
        // Statements: the column is how many steps from the entry they are met first.
        std::map<std::string_view, int> column;
        std::map<int, int> rows;  // filled, by column
        std::vector<std::string_view> queue(1, entry.id);
        column[entry.id] = 0;
        for (std::size_t i = 0; i < queue.size(); i++) {
            const std::string_view id = queue[i];
            for (const std::string_view to : next[id]) if (!places.contains(to) && column.emplace(to, column[id] + 1).second) queue.push_back(to);
        }
        const auto tallest = [&] { return std::ranges::max_element(rows, {}, [](const auto& r) { return r.second; })->second; };
        for (const std::string_view id : queue) places[id] = {column[id] * kColumn, band + rows[column[id]]++ * kRow};
        // Then what they read, below the first column that does, and what that reads.
        const int deepest = tallest();
        for (bool placed = true; placed;) {
            placed = false;
            for (const GraphNode& n : all) {
                const auto pins = ports_of.find(n.id);
                if (places.contains(n.id) || pins->second.runs() || pins->second.leads_on()) continue;
                for (const std::string_view reader : readers[n.id]) {
                    const auto at = places.find(reader);
                    if (at == places.end() || (!column.contains(reader) && at->second.y < band)) continue;
                    const int c = static_cast<int>(std::floor(at->second.x / kColumn + 0.5));
                    const int row = std::max(rows[c], deepest);
                    rows[c] = row + 1;
                    places[n.id] = {c * kColumn - kColumn / 2, band + row * kRow + kRow / 2};
                    placed = true;
                    break;
                }
            }
        }
        band += (tallest() + 1) * kRow;
    }
    int left = 0;
    for (const GraphNode& n : all) if (!places.contains(n.id)) places[n.id] = {left++ * kColumn, band};
    for (GraphNode& n : all) put(n, places.at(n.id).x, places.at(n.id).y);
    done("Arrange");
}

// --- Links ------------------------------------------------------------------------------------------------

std::optional<GraphEditor::Link> GraphEditor::oriented(std::string_view body, std::string_view node_a, std::string_view port_a, std::string_view node_b, std::string_view port_b) const {
    const Ports a = ports(body, node_a), b = ports(body, node_b);
    if (a.output(port_a) != nullptr && b.input(port_b) != nullptr) return Link{node_a, port_a, node_b, port_b};
    if (a.input(port_a) != nullptr && b.output(port_b) != nullptr) return Link{node_b, port_b, node_a, port_a};
    return std::nullopt;
}

std::string GraphEditor::link_problem(std::string_view body, std::string_view node_a, std::string_view port_a, std::string_view node_b, std::string_view port_b) const {
    const auto l = oriented(body, node_a, port_a, node_b, port_b);
    if (!l) return "connect an output to an input";
    if (l->from_node == l->to_node) return "a node cannot link to itself";
    const PortType out = ports(body, l->from_node).output(l->from_port)->type, in = ports(body, l->to_node).input(l->to_port)->type;
    if (assign(out, in) != Assign::kNone) return {};
    if (out == PortType::kExec || in == PortType::kExec) return "exec pins only link to exec pins";
    return std::string(word(out)) + " does not convert to " + std::string(word(in));
}

std::string GraphEditor::connect(std::string_view body, std::string_view node_a, std::string_view port_a, std::string_view node_b, std::string_view port_b) {
    if (std::string why = link_problem(body, node_a, port_a, node_b, port_b); !why.empty()) return why;
    const Link l = *oriented(body, node_a, port_a, node_b, port_b);
    const bool exec = ports(body, l.from_node).output(l.from_port)->is_exec();
    const Part p = part(body);
    std::erase_if(p.edges, [&](const GraphEdge& e) { return exec ? e.from_node == l.from_node && e.from_port == l.from_port : e.to_node == l.to_node && e.to_port == l.to_port; });
    p.edges.push_back({std::string(l.from_node), std::string(l.from_port), std::string(l.to_node), std::string(l.to_port)});
    if (!exec) for (GraphNode& n : p.nodes) if (n.id == l.to_node) n.inputs.erase(std::string(l.to_port));  // the link replaces the literal
    done("Link");
    return {};
}

void GraphEditor::disconnect(std::string_view body, const GraphEdge& edge) {
    std::erase_if(part(body).edges, [&](const GraphEdge& e) { return !edge_before(e, edge) && !edge_before(edge, e); });
    done("Unlink");
}

void GraphEditor::disconnect_port(std::string_view body, std::string_view node, std::string_view port) {
    std::erase_if(part(body).edges, [&](const GraphEdge& e) { return (e.from_node == node && e.from_port == port) || (e.to_node == node && e.to_port == port); });
    done("Unlink");
}

// --- Variables and functions ------------------------------------------------------------------------------

void GraphEditor::add_variable(Param v) {
    if (std::ranges::find(graph.variables, v.name, &Param::name) != graph.variables.end()) throw std::invalid_argument("variable " + v.name + " exists");
    std::string what = "Add variable " + v.name;
    graph.variables.push_back(std::move(v));
    done(std::move(what));
}

void GraphEditor::set_variable(const Param& v) {
    for (Param& old : graph.variables) if (old.name == v.name) old.type = v.type, old.default_value = v.default_value;
    done("Edit variable " + v.name);
}

void GraphEditor::remove_variable(std::string_view name) {
    std::erase_if(graph.variables, [&](const Param& v) { return v.name == name; });
    done("Delete variable " + std::string(name));
}

void GraphEditor::rename_variable(std::string_view from, const std::string& to) {
    for (Param& v : graph.variables) if (v.name == from) v.name = to;
    rename_prop("variable", from, to, {});
    done("Rename variable " + std::string(from));
}

void GraphEditor::add_function(const std::string& id, std::vector<GraphPort> inputs, std::vector<GraphPort> outputs) {
    if (has_id(graph.functions, id)) throw std::invalid_argument("function " + id + " exists");
    GraphFunction f{id, std::move(inputs), std::move(outputs), {}, {}};
    f.nodes.push_back({"entry", std::string(kEntryNode), 1, 0, 0, {}, {}});
    f.nodes.push_back({"result", std::string(kReturnNode), 1, 400, 0, {}, {}});
    if (is_statement(f)) f.edges.push_back({"entry", std::string(kThen), "result", std::string(kExecIn)});
    graph.functions.push_back(std::move(f));
    done("Add function " + id);
}

void GraphEditor::set_signature(std::string_view id, const std::vector<GraphPort>& inputs, const std::vector<GraphPort>& outputs) {
    for (GraphFunction& f : graph.functions) if (f.id == id) f.inputs = inputs, f.outputs = outputs;
    done("Edit function " + std::string(id));
}

void GraphEditor::remove_function(std::string_view id) {
    std::erase_if(graph.functions, [&](const GraphFunction& f) { return f.id == id; });
    std::erase_if(layout.comments, [&](const GraphComment& c) { return c.function == id; });
    std::erase_if(layout.groups, [&](const GraphGroup& g) { return g.function == id; });
    annotation_done("Delete function " + std::string(id));
}

void GraphEditor::rename_function(std::string_view from, const std::string& to) {
    if (has_id(graph.functions, to)) throw std::invalid_argument("function " + to + " exists");
    std::string what = "Rename function " + std::string(from);
    rename_prop("function", from, to, kCallNode);
    for (GraphFunction& f : graph.functions) if (f.id == from) f.id = to;
    for (GraphComment& c : layout.comments) if (c.function == from) c.function = to;
    for (GraphGroup& g : layout.groups) if (g.function == from) g.function = to;
    annotation_done(std::move(what));
}

// In every node (of `kind`, when there is one) whose `prop` is `from`.
void GraphEditor::rename_prop(std::string_view prop, std::string_view from, const std::string& to, std::string_view kind) {
    const auto fix = [&](std::vector<GraphNode>& nodes) {
        for (GraphNode& n : nodes) {
            const std::string* s = text_prop(n, prop);
            if (s != nullptr && *s == from && (kind.empty() || n.kind == kind)) n.props.find(prop)->second = to;
        }
    };
    fix(graph.nodes);
    for (GraphFunction& f : graph.functions) fix(f.nodes);
}

// --- Comments and groups ----------------------------------------------------------------------------------

namespace {

void frame(GraphComment& c, double x, double y, double width, double height) {
    c.x = snapped(x), c.y = snapped(y);
    c.width = std::max(40.0, width), c.height = std::max(30.0, height);
}

}  // namespace

std::string GraphEditor::layout_id(const std::string& what) const {
    Ids used;
    for (const GraphComment& c : layout.comments) used.insert(c.id);
    for (const GraphGroup& g : layout.groups) used.insert(g.id);
    return free_id(what + "_1", what, used);
}

std::string GraphEditor::add_comment(const std::string& body, double x, double y, double width, double height, const std::string& text) {
    GraphComment c{.id = layout_id("comment"), .function = body, .text = text, .color = {}};
    frame(c, x, y, width, height);
    std::string id = c.id;
    layout.comments.push_back(std::move(c));
    annotation_done("Add comment");
    return id;
}

void GraphEditor::edit_comment(std::string_view id, double x, double y, double width, double height, const std::string& text, const std::string& color) {
    for (GraphComment& c : layout.comments) {
        if (c.id != id) continue;
        frame(c, x, y, width, height);
        c.text = text;
        c.color = color;
    }
    annotation_done("Edit comment");
}

void GraphEditor::move_comment(std::string_view id, double dx, double dy) {
    const auto c = find_id(layout.comments, id);
    if (c == layout.comments.end()) throw std::invalid_argument("no comment " + std::string(id));
    for (GraphNode& n : part(c->function).nodes) if (c->contains(n.x, n.y)) put(n, n.x + dx, n.y + dy);
    c->x = snapped(c->x + dx), c->y = snapped(c->y + dy);
    annotation_done("Move comment");
}

void GraphEditor::remove_comment(std::string_view id) {
    std::erase_if(layout.comments, [&](const GraphComment& c) { return c.id == id; });
    annotation_done("Delete comment");
}

std::string GraphEditor::group(const std::string& body, const std::vector<std::string>& nodes, const std::string& title) {
    GraphGroup g{layout_id("group"), body, title, {}, {}};
    for (const std::string& n : nodes) if (std::ranges::find(g.nodes, n) == g.nodes.end()) g.nodes.push_back(n);
    std::string id = g.id;
    layout.groups.push_back(std::move(g));
    annotation_done("Group");
    return id;
}

void GraphEditor::ungroup(std::string_view id) {
    std::erase_if(layout.groups, [&](const GraphGroup& g) { return g.id == id; });
    annotation_done("Ungroup");
}

// --- The clipboard ----------------------------------------------------------------------------------------

std::string GraphEditor::copy(std::string_view body, const Ids& ids) const {
    Graph clip{kClip, {}, {}, {}, {}};
    std::ranges::copy_if(nodes(body), std::back_inserter(clip.nodes), [&](const GraphNode& n) { return ids.contains(n.id); });
    std::ranges::copy_if(edges(body), std::back_inserter(clip.edges), [&](const GraphEdge& e) { return ids.contains(e.from_node) && ids.contains(e.to_node); });
    return write_json(write_graph(clip));
}

std::vector<std::string> GraphEditor::paste(std::string_view body, std::string_view clip, double x, double y) {
    Findings problems;
    const std::optional<Value> json = parse_json(clip, "clipboard", problems);
    const Value* id = json ? json->field("id") : nullptr;
    if (id == nullptr || *id != Value(kClip)) return {};
    RecordReader r(&*json, "clipboard", &problems);
    const Graph pasted = read_graph(r, Limits{}, &kClip);
    if (problems.has_errors() || pasted.nodes.empty()) return {};

    const double left = std::ranges::min_element(pasted.nodes, {}, &GraphNode::x)->x, top = std::ranges::min_element(pasted.nodes, {}, &GraphNode::y)->y;
    const Part p = part(body);
    Ids used = ids_of(p.nodes);
    std::map<std::string_view, std::string> renamed;
    std::vector<std::string> created;
    for (const GraphNode& n : pasted.nodes) {
        GraphNode added = n;
        added.id = free_id(n.id, utf8(utf16(n.id).substr(0, kMaxIdStem)), used);
        put(added, x + n.x - left, y + n.y - top);
        used.insert(added.id);
        renamed[n.id] = added.id;
        created.push_back(added.id);
        p.nodes.push_back(std::move(added));
    }
    for (const GraphEdge& e : pasted.edges) {
        const auto from = renamed.find(e.from_node), to = renamed.find(e.to_node);
        if (from != renamed.end() && to != renamed.end()) p.edges.push_back({from->second, e.from_port, to->second, e.to_port});
    }
    done(counted("Paste", created.size()));
    return created;
}

std::vector<std::string> GraphEditor::duplicate(std::string_view body, const Ids& ids) {
    std::optional<double> left, top;
    for (const GraphNode& n : nodes(body)) if (ids.contains(n.id)) left = std::min(left.value_or(n.x), n.x), top = std::min(top.value_or(n.y), n.y);
    if (!left) return {};
    return paste(body, copy(body, ids), *left + 40, *top + 40);
}

// --- The palette and what properties can be ---------------------------------------------------------------

std::vector<PaletteEntry> GraphEditor::palette(std::string_view body, std::string_view query) const {
    std::vector<PaletteEntry> out;
    for (const NodeKind& k : node_kinds()) {
        const bool of_function = k.id == kEntryNode || k.id == kReturnNode;
        if ((k.is_event() && !body.empty()) || (of_function && body.empty()) || k.id == kCallNode || k.id == kLuaCall) continue;
        out.push_back({std::string(k.id), std::string(k.title), std::string(k.category), std::string(k.doc)});
    }
    for (const Param& v : graph.variables) {
        ValueMap props;
        props.emplace("variable", v.name);
        out.push_back({"ui:variable.get", "Get " + v.name, "Variables", std::string(word(v.type)), props});
        out.push_back({"ui:variable.set", "Set " + v.name, "Variables", std::string(word(v.type)), props});
    }
    for (const GraphFunction& f : graph.functions) {
        out.push_back({std::string(kCallNode), f.id, "Functions", "graph function"});
        out.back().props.emplace("function", f.id);
    }
    for (const LuaFunction& f : env_->functions) {
        PaletteEntry e{std::string(kLuaCall), f.label(), "Lua", f.doc.empty() ? std::string("Lua function") + (f.async ? " (async)" : "") : f.doc};
        e.props.emplace("function", f.name);
        if (!f.module.empty()) e.props.emplace("module", f.module);
        out.push_back(std::move(e));
    }
    const std::string words = lower(stripped(query));
    std::erase_if(out, [&](const PaletteEntry& e) { return !matches(e, words); });
    std::ranges::stable_sort(out, {}, [&](const PaletteEntry& e) { return rank(e, words); });
    return out;
}

std::vector<std::string> GraphEditor::options(std::string_view body, std::string_view node, std::string_view prop) const {
    std::vector<std::string> out;
    const auto n = std::ranges::find(nodes(body), node, &GraphNode::id);
    const NodeKind* kind = n == nodes(body).end() ? nullptr : node_kind(n->kind);
    const PropSpec* spec = kind == nullptr ? nullptr : kind->prop(prop);
    if (spec == nullptr) return out;
    const auto add = [&](const auto& all, auto&& name) { for (const auto& item : all) out.emplace_back(std::invoke(name, item)); };
    const auto key = [](const auto& part) { return part.first; };
    const auto itself = [](const auto& s) { return s; };
    const Archive& doc = *env_->document;
    switch (spec->kind) {
        case PropKind::kElement: add(env_->elements, &ElementInfo::path); break;
        case PropKind::kVariable: add(graph.variables, &Param::name); break;
        case PropKind::kFunction: add(graph.functions, &GraphFunction::id); break;
        case PropKind::kModule: out.emplace_back(); add(env_->modules, itself); break;
        case PropKind::kLuaFunction: for (const LuaFunction& f : env_->functions) if (f.module == text_or(*n, "module")) out.push_back(f.name); break;
        case PropKind::kClip: add(doc.animations, key); break;
        case PropKind::kStateMachine: add(doc.state_machines, key); break;
        case PropKind::kMachineState: if (const auto m = doc.state_machines.find(text_or(*n, "machine")); m != doc.state_machines.end()) add(m->second.states, &StateMachine::State::name); break;
        case PropKind::kSignal: {
            const ElementInfo* target = env_->element(text_or(*n, "target"));
            const Component* contract = n->kind != kOnSignal ? env_->own_contract() : target == nullptr ? nullptr : target->contract();
            if (contract != nullptr) add(contract->signals, &SignalDef::name);
            break;
        }
        case PropKind::kEventName: for (int i = 0; i < kEventTypes; i++) out.emplace_back(ui::name(static_cast<EventType>(i))); break;
        case PropKind::kEnum: add(spec->options, itself); break;
        case PropKind::kStyleProperty: add(property_names(), itself); break;
        default: break;
    }
    return out;
}

std::vector<std::string> GraphEditor::targets(std::string_view body, std::string_view node) const {
    std::vector<std::string> out;
    const auto n = std::ranges::find(nodes(body), node, &GraphNode::id);
    const NodeKind* kind = n == nodes(body).end() ? nullptr : node_kind(n->kind);
    if (kind != nullptr) for (const PropSpec& p : kind->props) if (const std::string* path = p.kind == PropKind::kElement ? text_prop(*n, p.name) : nullptr) out.push_back(*path);
    return out;
}

std::vector<std::pair<std::string, std::string>> GraphEditor::nodes_targeting(std::string_view element) const {
    std::vector<std::pair<std::string, std::string>> out;
    const auto look = [&](const std::string& body) {
        for (const GraphNode& n : nodes(body)) if (const auto all = targets(body, n.id); std::ranges::find(all, element) != all.end()) out.emplace_back(body, n.id);
    };
    look("");
    for (const GraphFunction& f : graph.functions) look(f.id);
    return out;
}

}  // namespace mason::ui::author
