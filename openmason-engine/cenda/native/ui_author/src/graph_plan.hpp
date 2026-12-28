// A graph resolved and checked: every node with its kind and ports, the links by port, and per event or function the
// statements it runs. Code is only written from a plan without errors.
#pragma once

#include "graph_kinds.hpp"

#include <set>
#include <utility>

namespace mason::ui::author {

struct PlanNode {
    enum class Role { kEvent, kStatement, kPure, kEntry, kReturn, kInvalid };

    const GraphNode* node = nullptr;
    const NodeKind* kind = nullptr;  // null: unknown
    Ports ports = {};
    Role role = Role::kInvalid;
    std::vector<const PlanNode*> next = {};  // where its exec outputs lead, by port

    const std::string& id() const { return node->id; }
};

using PortKey = std::pair<std::string_view, std::string_view>;  // node, port

struct Unit {  // what one event or function runs
    const PlanNode* entry = nullptr;
    std::vector<const PlanNode*> nodes = {};   // depth first, the entry first
    std::vector<const PlanNode*> blocks = {};  // reached by several links: written once, as a local function
    bool may_wait = true;

    bool runs(const PlanNode* n) const { return members.contains(n); }
    std::set<const PlanNode*> members = {};
};

struct Body {  // the event graph, or a function's
    KindContext ctx;
    std::map<std::string_view, PlanNode> nodes = {};
    std::map<PortKey, const GraphEdge*> data_in = {}, exec_out = {};  // by the port that takes one link
    std::set<PortKey> read = {};  // outputs that something reads
    std::vector<Unit> units = {};

    std::string_view function_id() const { return ctx.function == nullptr ? std::string_view() : std::string_view(ctx.function->id); }
    const GraphEdge* link_into(const PlanNode& n, std::string_view port) const;
    const PlanNode* source(const PlanNode& n, std::string_view port) const;  // of a data input; null: not linked
    const PlanNode* after(const PlanNode& n, std::string_view port) const;   // of an exec output; null: nothing
};

class GraphPlan {
public:
    GraphPlan(const Graph& graph, const GraphEnvironment& env);
    GraphPlan(const GraphPlan&) = delete;  // its parts point at each other
    GraphPlan& operator=(const GraphPlan&) = delete;

    struct FunctionFacts {
        bool statement = false, latent = false;
        bool converter = false;  // one value in, one out: bindings can use it
    };

    const Graph& graph;
    const GraphEnvironment& env;
    std::vector<GraphDiagnostic> diagnostics;
    Body events;
    std::map<std::string_view, Body> functions;
    std::map<std::string_view, FunctionFacts> facts;

private:
    using Severity = Finding::Severity;
    void report(Severity s, std::string_view code, const Body& b, std::string_view node, std::string_view port, std::string message);
    void error(std::string_view code, const Body& b, std::string_view node, std::string_view port, std::string message) { report(Severity::kError, code, b, node, port, std::move(message)); }

    void check_signature(const GraphFunction& f);
    void resolve(Body& b, const std::vector<GraphNode>& nodes, const std::vector<GraphEdge>& edges);
    PlanNode resolve_node(const Body& b, const GraphNode& n);
    void check_props(const Body& b, const GraphNode& n, const NodeKind& kind);
    void link(Body& b, const GraphEdge& e);
    void check_inputs(const Body& b, const PlanNode& n);

    void data_cycles(const Body& b);
    void recursion();
    void latency();
    bool waits(const Body& b, const PlanNode& n) const;

    void find_units(Body& b);
    void walk(const Body& b, Unit& u);
    void idle_loops(const Body& b, const Unit& u);
    void check_unit(const Body& b, const Unit& u);
    void unreachable(const Body& b);
};

}  // namespace mason::ui::author
