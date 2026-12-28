// The Lua of a checked graph, and what a node kind writes it with.
//
// Variables are locals of the chunk, functions are fields of F and handlers of H; G.on_open attaches the handlers and
// starts open events as tasks, G.update and G.on_close run theirs. Outputs that later nodes read are locals of their
// unit. A statement that several links lead to is a local function, entered by "return b()": Lua's tail calls keep loops
// flat, and what enters it is always the last statement of its block. Pure nodes are worked out right before the
// statement that reads them, in a "do" block that ends before what follows, so that nesting follows branches only.
#pragma once

#include "graph_plan.hpp"

namespace mason::ui::author {

inline constexpr std::string_view kChunkArguments = "local ui, script, dbg, dbgv = ...";

std::string graph_chunk(const GraphPlan& plan, bool debug);  // from the chunk's arguments on; the plan has no errors

std::string lua_quote(std::string_view s);  // on one line, in ASCII
std::string lua_literal(const Value& v);
std::string lua_index(std::string_view table, std::string_view key);  // t.name or t["na-me"]

class LuaGenerator;

// How a kind writes one of its nodes. The compiler owns names, indentation, markers and the evaluation of inputs.
class Emit {
public:
    using Temporaries = std::map<PortKey, std::string>;
    Emit(LuaGenerator& to, const Body& body, const PlanNode& node, Temporaries& temporaries) : to_(to), body_(body), node_(node), temporaries_(temporaries) {}

    const GraphNode& node() const { return *node_.node; }
    const KindContext& context() const { return body_.ctx; }
    const Ports& ports() const { return node_.ports; }
    bool is_statement() const { return node_.role == PlanNode::Role::kStatement; }

    std::string_view prop(std::string_view name) const;  // its text, or its default
    bool is_default(std::string_view name) const;
    std::string in(std::string_view port) const;  // the value of an input: of its link, its literal, its default, or nil
    std::string out(std::string_view port);       // of a pure node: the local an output goes to
    std::string arguments() const;                // its data inputs: "a, b"
    std::string as_text(const std::string& value) const;

    // `pattern` with $name for an input, ^name for an output, @name for the element, #name for the variable and 'name' for
    // the quoted text a property holds, and {} for a table of the data inputs.
    std::string fill(std::string_view pattern);
    void write(std::string_view pattern);  // its lines
    void line(const std::string& lua);
    void request(const std::string& call);  // a line; waits for the call when the node's "wait" says so
    std::string local(std::string_view hint) const;  // a new name
    void set(std::string_view port, const std::string& value);  // an output of a statement; nothing when nobody reads it

    void open(const std::string& lua);  // "if x then"
    void between(const std::string& lua);  // "else"
    void close(const std::string& lua);
    bool leads_on(std::string_view port) const { return body_.after(node_, port) != nullptr; }
    void follow(std::string_view port);  // what an exec output leads to, here: the last thing in its block
    std::string follower(std::string_view port);  // the same as a local function, which comes back; empty: leads nowhere

private:
    void mark();

    LuaGenerator& to_;
    const Body& body_;
    const PlanNode& node_;
    Temporaries& temporaries_;  // outputs of the pure nodes around
};

}  // namespace mason::ui::author
