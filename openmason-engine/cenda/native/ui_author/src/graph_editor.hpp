// Edits of one behaviour graph and its annotations. Every edit works on the whole graph and names itself; undo and the
// document around are its owner's, who keeps what was there before.
#pragma once

#include "graph_kinds.hpp"

#include <set>

namespace mason::ui::author {

// --- Annotations ------------------------------------------------------------------------------------------

struct GraphComment {  // a frame on a body's canvas
    std::string id, function;  // function "": the event graph
    double x = 0, y = 0, width = 0, height = 0;
    std::string text, color;

    bool contains(double px, double py) const { return px >= x && py >= y && px <= x + width && py <= y + height; }
};

struct GraphGroup {  // nodes that are selected and moved together
    std::string id, function, title;
    std::vector<std::string> nodes;
    std::string color;
};

// Kept in the editor's part of a document, so that annotating a graph never makes its compiled Lua stale.
struct GraphLayout {
    std::vector<GraphComment> comments = {};
    std::vector<GraphGroup> groups = {};

    bool empty() const { return comments.empty() && groups.empty(); }
};
std::string layout_entry(std::string_view graph_id);
GraphLayout read_layout(std::string_view json);  // what is malformed is left out: layouts are advice
std::string write_layout(const GraphLayout& l);
Value value_of(const GraphLayout& l);

// --- The palette ------------------------------------------------------------------------------------------

struct PaletteEntry {  // a kind with properties filled in: a function of the document is found like a built-in node
    std::string kind, title, category, doc;
    ValueMap props = {};
};

// --- Edits ------------------------------------------------------------------------------------------------

// `body` is "" for the event graph, else a function's id; one that is not there throws std::invalid_argument.
class GraphEditor {
public:
    using Ids = std::set<std::string, std::less<>>;
    // Annotations are only looked at by edits that touch them. `env` may be null for edits that need no ports.
    GraphEditor(Graph g, GraphLayout l, const GraphEnvironment* env) : graph(std::move(g)), layout(std::move(l)), env_(env) {}

    Graph graph;
    GraphLayout layout;
    std::string label;       // what the last edit did; empty: nothing
    bool annotated = false;  // it wrote the annotations too

    Ports ports(std::string_view body, std::string_view node) const;  // none when they cannot be told
    std::string link_problem(std::string_view body, std::string_view node_a, std::string_view port_a, std::string_view node_b, std::string_view port_b) const;  // empty: they can be linked

    std::string add_node(std::string_view body, const std::string& kind, const ValueMap& props, double x, double y);  // its id
    void remove_nodes(std::string_view body, const Ids& ids);
    void move_nodes(std::string_view body, const Ids& ids, double dx, double dy);
    void place_node(std::string_view body, std::string_view id, double x, double y);
    void set_prop(std::string_view body, std::string_view id, const std::string& name, const std::optional<Value>& value);  // none: removes it
    void set_input(std::string_view body, std::string_view id, const std::string& port, const std::optional<Value>& value);
    // Every event in a band of its own, its statements in columns, the pure nodes they read below; the rest last.
    void arrange(std::string_view body);

    // In any order. An input or exec output that takes one link lets go of its old one. Why not, else empty.
    std::string connect(std::string_view body, std::string_view node_a, std::string_view port_a, std::string_view node_b, std::string_view port_b);
    void disconnect(std::string_view body, const GraphEdge& edge);
    void disconnect_port(std::string_view body, std::string_view node, std::string_view port);

    void add_variable(Param v);
    void set_variable(const Param& v);
    void remove_variable(std::string_view name);
    void rename_variable(std::string_view from, const std::string& to);
    void add_function(const std::string& id, std::vector<GraphPort> inputs, std::vector<GraphPort> outputs);
    void set_signature(std::string_view id, const std::vector<GraphPort>& inputs, const std::vector<GraphPort>& outputs);
    void remove_function(std::string_view id);
    void rename_function(std::string_view from, const std::string& to);

    std::string add_comment(const std::string& body, double x, double y, double width, double height, const std::string& text);  // its id
    void edit_comment(std::string_view id, double x, double y, double width, double height, const std::string& text, const std::string& color);
    void move_comment(std::string_view id, double dx, double dy);  // and the nodes in its frame
    void remove_comment(std::string_view id);
    std::string group(const std::string& body, const std::vector<std::string>& nodes, const std::string& title);  // its id
    void ungroup(std::string_view id);

    std::string copy(std::string_view body, const Ids& ids) const;  // the nodes and the links among them, as JSON
    std::vector<std::string> paste(std::string_view body, std::string_view clip, double x, double y);  // the new ids; none for other text
    std::vector<std::string> duplicate(std::string_view body, const Ids& ids);

    std::vector<PaletteEntry> palette(std::string_view body, std::string_view query) const;  // the best first
    std::vector<std::string> options(std::string_view body, std::string_view node, std::string_view prop) const;  // what a property can be; empty: anything
    std::vector<std::string> targets(std::string_view body, std::string_view node) const;  // the elements it names
    std::vector<std::pair<std::string, std::string>> nodes_targeting(std::string_view element) const;  // {body, node}

private:
    struct Part {
        std::vector<GraphNode>& nodes;
        std::vector<GraphEdge>& edges;
    };
    struct Link {
        std::string_view from_node, from_port, to_node, to_port;
    };

    const GraphFunction* function(std::string_view body) const;
    Part part(std::string_view body);
    const std::vector<GraphNode>& nodes(std::string_view body) const { return const_cast<GraphEditor*>(this)->part(body).nodes; }
    const std::vector<GraphEdge>& edges(std::string_view body) const { return const_cast<GraphEditor*>(this)->part(body).edges; }
    std::optional<Link> oriented(std::string_view body, std::string_view node_a, std::string_view port_a, std::string_view node_b, std::string_view port_b) const;
    template <typename Fn>
    void update_node(std::string_view body, std::string_view id, std::string what, Fn&& fn);
    void rename_prop(std::string_view prop, std::string_view from, const std::string& to, std::string_view kind);
    std::string layout_id(const std::string& what) const;
    void done(std::string what);  // names the edit and brings the graph into the order of its file
    void annotation_done(std::string what) { annotated = true, done(std::move(what)); }

    const GraphEnvironment* env_;
};

}  // namespace mason::ui::author
