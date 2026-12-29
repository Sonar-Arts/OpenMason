// A UI document: immutable, shared by every instance of it. The parts here are what an archive stores as JSON entries
// (docs/ui-program/omui-sbui-wire-contract.md section 5) and what the runtime runs; `unknown` fields are kept for the
// writer. The readers bring a part into its canonical order; what is wrong is reported when the reader reports.
#pragma once

#include "record.hpp"

#include <array>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace mason::ui {

enum class BindingMode { kToTarget, kTwoWay, kToSource, kOnce };
template <>
struct Words<BindingMode> { static constexpr std::string_view names[] = {"to-target", "two-way", "to-source", "once"}; };

struct Binding {
    std::string target;  // "prop:text", "style:color", "class:active"
    std::string path;
    BindingMode mode = BindingMode::kToTarget;
    std::string converter;  // empty: none
    ValueMap unknown = {};
};

struct Override {
    std::string target;
    ValueMap props, style;
    std::vector<std::string> add_classes, remove_classes;
    ValueMap unknown = {};
};

struct Node;
using NodeList = std::vector<std::shared_ptr<const Node>>;

struct ComponentUse {
    std::string component;
    ValueMap params;
    std::vector<Override> overrides;
    std::map<std::string, NodeList, std::less<>> slots;
    ValueMap unknown = {};
};

struct Node {
    std::string id, name, type;
    int type_version = 1;
    std::vector<std::string> classes;
    ValueMap props, style;
    std::string data_source;  // empty: none
    std::vector<Binding> bindings;
    std::optional<ComponentUse> instance;
    NodeList children;
    ValueMap unknown;
};

enum class ValueType { kBool, kInt, kNumber, kString, kColor, kAsset, kList, kObject };
template <>
struct Words<ValueType> { static constexpr std::string_view names[] = {"bool", "int", "number", "string", "color", "asset", "list", "object"}; };
bool accepts(ValueType type, const Value& value);
// Why `value` cannot be the property `name` of a widget; empty when it can. `keywords`: what a string may be, sorted; empty: any.
std::string property_problem(const std::string& name, ValueType type, const std::vector<std::string>& keywords, const Value& value);
bool is_hex_color(std::string_view s);  // "#RRGGBB" or "#RRGGBBAA"

struct Param {
    std::string name;
    ValueType type = ValueType::kString;
    std::optional<Value> default_value = {};
    ValueMap unknown = {};
};

struct Slot {
    std::string name, host;
    ValueMap unknown = {};
};

struct SignalDef {  // what a component's script may raise on its instance
    std::string name;
    std::vector<Param> args;
    ValueMap unknown = {};
};

struct Component {
    std::vector<Param> params;
    std::vector<SignalDef> signals;
    std::vector<Slot> slots;
    ValueMap unknown = {};
};

// A named curve, or a cubic bezier when one is given.
struct Easing {
    enum class Curve { kLinear, kIn, kOut, kInOut, kStep } curve = Curve::kLinear;
    std::optional<std::array<double, 4>> bezier = {};

    float apply(float u) const;
    friend bool operator==(const Easing&, const Easing&) = default;
};
template <>
struct Words<Easing::Curve> { static constexpr std::string_view names[] = {"linear", "ease-in", "ease-out", "ease-in-out", "step"}; };

// Why its bezier is none; empty when it is fine or there is none.
std::string bezier_problem(const Easing& e);

struct Transition {
    std::string property;  // or "all"
    double duration = 0, delay = 0;
    Easing easing = {};
    ValueMap unknown = {};
    friend bool operator==(const Transition&, const Transition&) = default;
};

struct Rule {
    std::string selector;
    ValueMap style;
    std::vector<Transition> transitions;
    ValueMap unknown = {};
};

struct Sheet {
    std::string id;
    ValueMap variables;
    std::vector<std::string> custom_states;
    std::vector<Rule> rules;
    ValueMap unknown = {};
};

struct Animations;  // animation_model.hpp

// document.json.
struct Content {
    std::shared_ptr<const Node> root;
    std::vector<std::string> style_sheets;
    std::string code_behind;  // empty: none
    std::optional<Component> component;
    ValueMap unknown = {};
};

struct Document : Content {
    std::string id;
    bool is_component = false;
    std::map<std::string, std::shared_ptr<const Sheet>, std::less<>> styles;
    std::shared_ptr<const Animations> animations;  // clips and state machines; never null once read
    std::map<std::string, std::string, std::less<>> scripts;  // embedded Lua sources
    std::vector<std::string> script_dependencies;             // shared modules it declares
    bool has_graphs = false;                                  // behaviour graphs, which the host compiles
    int ui_api = 1;                                           // the `ui` API its scripts are written for
};

inline constexpr int kMaxVersion = 1'000'000;
inline constexpr double kMaxSeconds = 3600;

struct TreeLimits {
    int nodes = 20'000, depth = 48;
};
Content read_content(RecordReader& r, const TreeLimits& limits);
// `id`: what the entry's name says the part is called; one that disagrees is reported.
Sheet read_sheet(RecordReader& r, const std::string* id = nullptr);
Value write_content(const Content& c, Form form = Form::kCanonical);
Value write_node(const Node& n, Form form = Form::kCanonical);
Value write_sheet(const Sheet& s, Form form = Form::kCanonical);
std::string read_part_id(RecordReader& r, std::string_view what, const std::string* id);
// {name, type, default?}: a parameter, an event's argument, a graph's variable.
Param read_param(RecordReader& r);
Value write_param(const Param& p, Form form = Form::kCanonical);
Easing read_easing(RecordReader& r);  // its fields "easing" and "bezier"
Easing read_easing(RecordReader& r, Easing::Curve curve);  // "bezier"; "easing" was read before
void write_bezier(RecordWriter& w, const Easing& e);

// From values a program made, which nothing is reported about.
std::shared_ptr<const Node> read_node(const Value& value);
std::shared_ptr<const Sheet> read_sheet(const Value& value);
// {id, kind, document, styles: {id: sheet}, animations: {id: clip}, stateMachines: {id: machine}, scripts: {id: source},
// scriptDependencies: [id], graphs: [id], uiApi}
std::shared_ptr<const Document> read_document(const Value& value);

// Relative data paths (".", ".items[2].name") against a value; null (the pointer) when absent or not relative.
bool is_relative_path(std::string_view path);
const Value* eval_path(const Value* root, std::string_view path);

}  // namespace mason::ui
