// A UI document as the runtime reads it: immutable, shared by every instance. Built from the plain values the format
// codecs write (DocumentCodec, StyleCodec, ...), which have validated them already: whatever is missing or odd here
// takes its default, nothing is reported twice.
#pragma once

#include "value.hpp"

#include <array>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace mason::ui {

using ValueMap = std::map<std::string, Value, std::less<>>;

enum class BindingMode { kToTarget, kTwoWay, kToSource, kOnce };

struct Binding {
    std::string target;  // "prop:text", "style:color", "class:active"
    std::string path;
    BindingMode mode = BindingMode::kToTarget;
    std::string converter;  // empty: none
};

struct Override {
    std::string target;
    ValueMap props, style;
    std::vector<std::string> add_classes, remove_classes;
};

struct Node;
using NodeList = std::vector<std::shared_ptr<const Node>>;

struct ComponentUse {
    std::string component;
    ValueMap params;
    std::vector<Override> overrides;
    std::map<std::string, NodeList, std::less<>> slots;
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
};

enum class ValueType { kBool, kInt, kNumber, kString, kColor, kAsset, kList, kObject };
bool accepts(ValueType type, const Value& value);
bool is_hex_color(std::string_view s);  // "#RRGGBB" or "#RRGGBBAA"
std::string_view wire_name(ValueType type);
std::optional<ValueType> value_type(std::string_view wire);

struct Param {
    std::string name;
    ValueType type = ValueType::kString;
    Value default_value;
};

struct Slot {
    std::string name, host;
};

struct SignalDef {  // what a component's script may raise on its instance
    std::string name;
    std::vector<Param> args;
};

struct Component {
    std::vector<Param> params;
    std::vector<Slot> slots;
    std::vector<SignalDef> signals;
};

// A named curve, or a cubic bezier when one is given.
struct Easing {
    enum class Curve { kLinear, kIn, kOut, kInOut, kStep } curve = Curve::kLinear;
    std::optional<std::array<double, 4>> bezier = {};

    float apply(float u) const;
    friend bool operator==(const Easing&, const Easing&) = default;
};
std::optional<Easing::Curve> easing_curve(std::string_view wire);
Easing read_easing(const Value& value);  // its fields "easing" and "bezier"

struct Transition {
    std::string property;  // or "all"
    double duration = 0, delay = 0;
    Easing easing;
    friend bool operator==(const Transition&, const Transition&) = default;
};

struct Rule {
    std::string selector;
    ValueMap style;
    std::vector<Transition> transitions;
};

struct Sheet {
    std::string id;
    ValueMap variables;
    std::vector<std::string> custom_states;
    std::vector<Rule> rules;
};

struct Animations;  // animation_model.hpp

struct Document {
    std::string id;
    bool is_component = false;
    std::shared_ptr<const Node> root;
    std::vector<std::string> style_sheets;
    std::string code_behind;
    std::optional<Component> component;
    std::map<std::string, std::shared_ptr<const Sheet>, std::less<>> styles;
    std::shared_ptr<const Animations> animations;  // clips and state machines; never null once read
    std::map<std::string, std::string, std::less<>> scripts;  // embedded Lua sources
    std::vector<std::string> script_dependencies;             // shared modules it declares
    bool has_graphs = false;                                  // behaviour graphs, which the host compiles
    int ui_api = 1;                                           // the `ui` API its scripts are written for
};

std::shared_ptr<const Node> read_node(const Value& value);
std::shared_ptr<const Sheet> read_sheet(const Value& value);
// {id, kind, document, styles: {id: sheet}, animations: {id: clip}, stateMachines: {id: machine}, scripts: {id: source},
// scriptDependencies: [id], graphs: [id], uiApi}
std::shared_ptr<const Document> read_document(const Value& value);

// Relative data paths (".", ".items[2].name") against a value; null (the pointer) when absent or not relative.
bool is_relative_path(std::string_view path);
const Value* eval_path(const Value* root, std::string_view path);

}  // namespace mason::ui
