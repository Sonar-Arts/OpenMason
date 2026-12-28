// Behaviour graphs (docs/ui-program/ui-graphs.md): what a graph sees of its document, the checks, and the Lua it is
// compiled to. The graph file stays canonical; generated Lua is a cache keyed to its source, its inputs and the compiler.
#pragma once

#include "document_source.hpp"
#include "sbui.hpp"

#include <compare>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace mason::ui {

enum class PortType { kExec, kAny, kBool, kInt, kNumber, kString, kColor, kAsset, kList, kObject };  // from kBool on: ValueType
template <>
struct Words<PortType> { static constexpr std::string_view names[] = {"exec", "any", "bool", "int", "number", "string", "color", "asset", "list", "object"}; };

}  // namespace mason::ui

namespace mason::ui::author {

inline constexpr std::string_view kGraphCompiler = "omui-graphc";
// Goes up whenever the same graph compiles to other code; caches of another version are compiled again.
inline constexpr std::string_view kGraphCompilerVersion = "2";

// --- Ports ------------------------------------------------------------------------------------------------

enum class Assign { kNone, kDirect, kToText };  // how a value gets from an output to an input
// Exec only meets exec; "any" meets every data type; an int is a number; colours and assets are strings; numbers and
// booleans are written out for a text input.
Assign assign(PortType from, PortType to);
constexpr PortType port_type(ValueType t) { return static_cast<PortType>(static_cast<int>(t) + static_cast<int>(PortType::kBool)); }
bool accepts_literal(PortType type, const Value& v);

inline constexpr std::string_view kExecIn = "exec", kThen = "then";

struct Port {
    std::string name;
    PortType type = PortType::kAny;
    std::optional<Value> default_value = {};  // of an input that is neither linked nor set
    bool optional = false;                    // an input that may stay empty (nil)
    std::string doc = {};

    bool is_exec() const { return type == PortType::kExec; }
};

struct Ports {  // exec ports first
    std::vector<Port> inputs = {}, outputs = {};

    const Port* input(std::string_view name) const;
    const Port* output(std::string_view name) const;
    bool runs() const;  // has an exec input
    bool leads_on() const;  // has an exec output
};

// --- What a graph sees ------------------------------------------------------------------------------------

struct ElementInfo {
    std::string path, type;  // node ids joined through component instances: "resume/label"
    std::shared_ptr<const Archive> component = {};  // of an instance; null when it cannot be found

    const Component* contract() const { return component == nullptr || !component->document.component ? nullptr : &*component->document.component; }
};

struct LuaFunction {  // one a graph may call (lua_signatures.hpp)
    std::string module, name;  // module "": the code-behind
    bool global = false;       // else a field of the table its module returns
    std::vector<Port> params, returns;
    bool async = false;        // may wait
    std::string doc;
    int line = 0;

    std::string label() const { return module.empty() ? name : module + "." + name; }
};

struct GraphEnvironment {
    const Archive* document;  // has to outlive this
    std::vector<ElementInfo> elements = {};  // in tree order
    std::map<std::string, std::size_t, std::less<>> by_path = {};
    std::vector<LuaFunction> functions = {};
    std::vector<std::string> modules = {};  // what `require` finds

    const ElementInfo* element(std::string_view path) const;
    const LuaFunction* function(std::string_view module, std::string_view name) const;
    const Component* own_contract() const { return document->document.component ? &*document->document.component : nullptr; }
};
GraphEnvironment graph_environment(const Archive& document, const DocumentSource& source);

// --- Checks and code --------------------------------------------------------------------------------------

struct GraphDiagnostic {
    Finding::Severity severity = Finding::Severity::kError;
    std::string_view code = {};  // a GraphDiagnostic.Code by name
    std::string function = {}, node = {}, port = {}, message = {};  // function "": the event graph; node, port "": all of it

    bool is_error() const { return severity == Finding::Severity::kError; }
    friend auto operator<=>(const GraphDiagnostic&, const GraphDiagnostic&) = default;
};
std::string location(std::string_view graph_id, const GraphDiagnostic& d);  // "behaviors#fn:log_click/print.message"
std::string pointer(const Graph& g, const GraphDiagnostic& d);  // the JSON pointer of its node in the graph's file

struct CompiledGraph {
    std::string graph_id;
    std::optional<std::string> lua = {};  // none: it has errors
    std::string source_sha256;
    bool debug = false;
    std::vector<GraphDiagnostic> diagnostics = {};  // errors first
};

// Every problem, in the order they are found.
std::vector<GraphDiagnostic> validate_graph(const Graph& g, const GraphEnvironment& env);
void errors_first(std::vector<GraphDiagnostic>& all);
// `debug`: with the calls that a preview's highlights, watches and breakpoints need.
CompiledGraph compile_graph(const Graph& g, const GraphEnvironment& env, bool debug);

std::string graph_source_sha256(const Graph& g);  // of its file
// What the Lua depends on besides the graph: the signatures of the functions and signals it uses.
std::string graph_inputs_sha256(const Graph& g, const GraphEnvironment& env);
std::string recorded_inputs(std::string_view lua);  // the one compiled Lua names; empty: none

std::string derived_graph_name(std::string_view graph_id);  // below derived/
// The release Lua of every graph. Throws a FormatError with every problem when one has errors.
std::vector<DerivedInput> derived_graphs(const Archive& document, const DocumentSource& source);

// "Convert to script": the Lua of a release build as a module its author owns from then on.
std::string graph_script(const CompiledGraph& compiled);

struct SourceLine {  // whose a line of compiled Lua is; node "": nobody's
    std::string function = {}, node = {}, kind = {};
    bool marker = false;  // the comment that says so
};
std::vector<SourceLine> graph_source_map(std::string_view lua);

// --- As values --------------------------------------------------------------------------------------------

// A document with what its graphs see of others: {document: archive, components: {id: archive}, scripts: {id: text}}.
struct GraphScene {
    explicit GraphScene(const Value& v);
    GraphScene(const GraphScene&) = delete;
    GraphScene& operator=(const GraphScene&) = delete;

    Archive document;
    GraphEnvironment env;
};
Value value_of(const Ports& p);
Value value_of(const std::string& graph_id, const std::vector<GraphDiagnostic>& all);
Graph graph_from(const Value& v);

}  // namespace mason::ui::author
