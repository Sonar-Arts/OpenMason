// A whole .omui document (wire contract section 5): the authoritative, editable source. Its parts are the runtime's
// (native/ui), with the graphs, dependency table and manifest only authoring needs.
#pragma once

#include "animation_model.hpp"
#include "document.hpp"
#include "entries.hpp"

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace mason::ui {

enum class DependencyKind { kTexture, kSprites, kImage, kComponent, kStylesheet, kScript, kFont, kSound };
template <>
struct Words<DependencyKind> { static constexpr std::string_view names[] = {"texture", "sprites", "image", "component", "stylesheet", "script", "font", "sound"}; };
enum class DependencyMode { kShared, kEmbedded };
template <>
struct Words<DependencyMode> { static constexpr std::string_view names[] = {"shared", "embedded"}; };

}  // namespace mason::ui

namespace mason::ui::author {

struct Version {
    int major = 1, minor = 0;
    std::string text() const { return std::to_string(major) + "." + std::to_string(minor); }
    friend auto operator<=>(const Version&, const Version&) = default;
};
std::optional<Version> parse_version(std::string_view text);  // "MAJOR.MINOR"

struct HostRequirement {
    std::string id;
    int version = 1;
    bool optional = false;
    ValueMap unknown = {};
};

// What a document needs of its host.
struct Requirements {
    int ui_api = 1;
    std::string layout_semantics;
    std::vector<std::string> features;  // "requires": sorted, unique
    std::vector<HostRequirement> host_apis, providers;  // sorted by id
};

struct Manifest : Requirements {
    Version schema;
    std::string document_id;
    bool is_component = false;
    std::string display_name;
    ValueMap unknown = {};
};

struct Dependency {
    std::string id;
    DependencyKind kind = DependencyKind::kImage;
    std::optional<std::string> version;
    std::string sha256;
    int64_t size = 0;  // 0: unknown
    DependencyMode mode = DependencyMode::kShared;
    std::optional<std::string> entry, source_hint;
    std::vector<std::string> requires_ids;  // sorted, unique
    bool optional = false;
    std::optional<std::string> fallback, license;
    ValueMap unknown = {};

    bool embedded() const { return mode == DependencyMode::kEmbedded; }
};

struct Dependencies {
    std::vector<Dependency> rows;  // sorted by id
    ValueMap unknown = {};

    const Dependency* find(std::string_view id) const;
};

struct GraphNode {
    std::string id, kind;
    int kind_version = 1;
    double x = 0, y = 0;
    ValueMap inputs, props, unknown = {};
    friend bool operator==(const GraphNode&, const GraphNode&) = default;
};

struct GraphEdge {
    std::string from_node, from_port, to_node, to_port;
    ValueMap unknown = {};
    friend bool operator==(const GraphEdge&, const GraphEdge&) = default;
};
bool edge_before(const GraphEdge& a, const GraphEdge& b);  // their order in a file

struct GraphPort {
    std::string name, type;  // "exec" or a ValueType
    ValueMap unknown = {};
};

struct GraphFunction {
    std::string id;
    std::vector<GraphPort> inputs, outputs;
    std::vector<GraphNode> nodes;  // sorted by id
    std::vector<GraphEdge> edges;  // sorted
    ValueMap unknown = {};
};

struct Graph {
    std::string id;
    std::vector<Param> variables;  // sorted by name
    std::vector<GraphNode> nodes;  // sorted by id
    std::vector<GraphEdge> edges;  // sorted
    std::vector<GraphFunction> functions;  // sorted by id
    ValueMap unknown = {};
};

template <typename T>
using Parts = std::map<std::string, T, std::less<>>;  // by id

struct Archive {
    Manifest manifest;
    Content document;
    Parts<Sheet> styles;
    Parts<Graph> graphs;
    Parts<Clip> animations;
    Parts<StateMachine> state_machines;
    Parts<std::string> scripts;
    Dependencies dependencies;
    ByteMap assets, editor, extra;  // by entry name
};

// Calls fn(node) for `root` and what is in it, slots included: a node, its children, its slots' content.
template <typename Fn>
void each_node(const Node& root, Fn&& fn) {
    fn(root);
    for (const auto& c : root.children) each_node(*c, fn);
    if (root.instance) for (const auto& [slot, nodes] : root.instance->slots) for (const auto& c : nodes) each_node(*c, fn);
}

// --- Parts as records -------------------------------------------------------------------------------------

Manifest read_manifest(RecordReader& r);
Value write_manifest(const Manifest& m, Form form = Form::kCanonical);
std::vector<HostRequirement> read_hosts(RecordReader& r, std::string_view key);
Value write_host(const HostRequirement& h, Form form = Form::kCanonical);
Dependencies read_dependencies(RecordReader& r);
Dependency read_dependency(RecordReader& r);
Value write_dependencies(const Dependencies& d, Form form = Form::kCanonical);
Value write_dependency(const Dependency& d, Form form = Form::kCanonical);
Graph read_graph(RecordReader& r, const Limits& limits, const std::string* id = nullptr);
Value write_graph(const Graph& g, Form form = Form::kCanonical);
Value write_graph_node(const GraphNode& n, Form form = Form::kCanonical);
Value write_graph_edge(const GraphEdge& e, Form form = Form::kCanonical);
std::vector<GraphNode> read_graph_nodes(RecordReader& r);
std::vector<GraphEdge> read_graph_edges(RecordReader& r);

// A document as a program holds it, and back: {manifest, document, styles: {id: sheet}, graphs, animations,
// stateMachines, scripts: {id: source}, dependencies, assets: {entry: bytes}, editor, extraEntries}. Nothing is checked.
Archive archive_from(const Value& v);
Value value_of(const Archive& a);
Value value_of(const ByteMap& m);
ByteMap bytes_from(const Value* v);

}  // namespace mason::ui::author
