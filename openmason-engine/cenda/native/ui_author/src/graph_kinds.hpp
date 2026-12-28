// The node kinds a graph is made of: data, and small functions where a kind needs more than data. A node's role follows
// from its ports: an event starts a chain, a node with an exec input is a statement, one without is evaluated where a
// statement reads it.
#pragma once

#include "graph.hpp"

namespace mason::ui {

// What a property names or holds: which editor it gets and what is checked.
enum class PropKind {
    kText, kIdent, kElement, kVariable, kFunction, kLuaFunction, kModule, kClip, kStateMachine, kMachineState, kEnum, kBool, kInt, kParams, kNames, kDataPath, kAction,
    kStyleProperty, kWidgetProperty, kSignal, kEventName, kTemplate,
};
template <>
struct Words<PropKind> {
    static constexpr std::string_view names[] = {"TEXT", "IDENT", "ELEMENT", "VARIABLE", "FUNCTION", "LUA_FUNCTION", "MODULE", "CLIP", "STATE_MACHINE", "MACHINE_STATE", "ENUM",
                                                 "BOOL", "INT", "PARAMS", "NAMES", "DATA_PATH", "ACTION", "STYLE_PROPERTY", "WIDGET_PROPERTY", "SIGNAL", "EVENT_NAME", "TEMPLATE"};
};

}  // namespace mason::ui

namespace mason::ui::author {

inline constexpr std::string_view kEntryNode = "ui:function.entry", kReturnNode = "ui:function.return", kCallNode = "ui:function.call", kLuaCall = "lua:call",
                                  kOnSignal = "ui:event.signal", kOnCustom = "ui:event.custom", kEmitSignal = "ui:signal.emit";

struct PropSpec {
    std::string_view name;
    PropKind kind = PropKind::kText;
    bool required = false;
    std::optional<Value> default_value = {};
    std::vector<std::string_view> options = {};  // of a kEnum
    std::string_view doc = {};
};

struct KindContext {  // where a node is
    const GraphEnvironment& env;
    const Graph& graph;
    const GraphFunction* function = nullptr;  // null: the event graph

    const Param* variable(std::string_view name) const;
    const GraphFunction* function_named(std::string_view id) const;
};

struct Problem {
    std::string_view code;
    std::string message;
};

class Emit;  // graph_lua.hpp

enum class Trigger { kNone, kOpen, kClose, kUpdate, kHandler };  // when an event runs; closing and updates may not wait

struct NodeKind {
    std::string_view id, title, category, doc = {};
    std::vector<PropSpec> props = {};
    Ports ports = {};
    Ports (*resolve)(const KindContext&, const GraphNode&) = nullptr;  // ports that depend on the node; may throw
    std::string_view lua = {};       // what it writes (Emit::fill); of a handler, what attaches it
    void (*write)(Emit&) = nullptr;  // instead of `lua`
    std::vector<Problem> (*check)(const KindContext&, const GraphNode&) = nullptr;
    bool latent = false;     // always waits; one with a property "wait" does when that says so
    bool owns_flow = false;  // writes what follows it itself
    Trigger trigger = Trigger::kNone;
    std::string_view arguments = {};  // of an event's handler
    int version = 1;  // the newest kindVersion understood

    bool is_event() const { return trigger != Trigger::kNone; }
    const PropSpec* prop(std::string_view name) const;
    Ports ports_of(const KindContext& ctx, const GraphNode& n) const { return resolve != nullptr ? resolve(ctx, n) : ports; }
    bool waits(const KindContext& ctx, const GraphNode& n) const;
};

const std::vector<NodeKind>& node_kinds();  // by category
const NodeKind* node_kind(std::string_view id);

// --- Reading a node ---------------------------------------------------------------------------------------

const std::string* text_prop(const GraphNode& n, std::string_view name);  // null: absent or no text
std::string_view text_or(const GraphNode& n, std::string_view name, std::string_view fallback = {});
bool flag_prop(const GraphNode& n, std::string_view name, bool fallback);

const LuaFunction* called_lua(const GraphEnvironment& env, const GraphNode& n);
const SignalDef* signal_of(const Component* contract, const GraphNode& n);  // the one its "signal" names
const SignalDef* handled_signal(const GraphEnvironment& env, const GraphNode& n);  // of its "target"

std::vector<Port> function_ports(const std::vector<GraphPort>& ports, bool exec);
inline bool is_statement(const GraphFunction& f) { return !function_ports(f.inputs, true).empty(); }

// --- Building kinds ---------------------------------------------------------------------------------------

PropSpec required(std::string_view name, PropKind kind, std::string_view doc);
PropSpec optional(std::string_view name, PropKind kind, std::optional<Value> fallback, std::string_view doc);
PropSpec choice(std::string_view name, std::string_view fallback, std::vector<std::string_view> options, std::string_view doc);
PropSpec target(std::string_view doc = "the element");

Port exec(std::string_view name);
Port data(std::string_view name, PortType type, std::string_view doc = {});  // an output, or an input that needs a value
Port input(std::string_view name, PortType type, Value fallback, std::string_view doc = {});
Port optional_input(std::string_view name, PortType type, std::string_view doc = {});
Ports statement_ports(std::vector<Port> inputs = {}, std::vector<Port> outputs = {});  // with exec and then
Ports event_ports(std::vector<Port> outputs = {});                                     // with then

std::vector<NodeKind> event_kinds();
std::vector<NodeKind> flow_kinds();
std::vector<NodeKind> value_kinds();
std::vector<NodeKind> element_kinds();
std::vector<NodeKind> host_kinds();
std::vector<NodeKind> call_kinds();

}  // namespace mason::ui::author
