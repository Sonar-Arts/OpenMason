// The flow of a chain, and what is worked out where a statement reads it: comparisons, math, text, data, variables.
#include "graph_kinds.hpp"
#include "graph_lua.hpp"
#include "lua_signatures.hpp"

#include <algorithm>

namespace mason::ui::author {

namespace {

using enum PortType;

constexpr int kMaxSequence = 16;

// Null: no whole number.
const double* sequence_count(const GraphNode& n) {
    const auto it = n.props.find("count");
    const double* count = it == n.props.end() ? nullptr : it->second.number();
    return count == nullptr || !is_integral(*count) ? nullptr : count;
}

std::string step(int i) { return "then" + std::to_string(i); }

Ports sequence_ports(const KindContext&, const GraphNode& n) {
    const double* count = sequence_count(n);
    const int steps = count == nullptr ? 2 : static_cast<int>(std::clamp(*count, 2.0, double{kMaxSequence}));
    Ports out{statement_ports().inputs, {}};
    for (int i = 0; i < steps; i++) out.outputs.push_back(exec(step(i)));
    return out;
}

std::vector<Problem> check_sequence(const KindContext&, const GraphNode& n) {
    std::vector<Problem> out;
    const double* count = sequence_count(n);
    if (count != nullptr && (*count < 2 || *count > kMaxSequence)) out.push_back({"INVALID_PROP", "count must be an integer from 2 to " + std::to_string(kMaxSequence)});
    return out;
}

void write_sequence(Emit& e) {  // functions, so that what ends in one comes back for the next
    std::vector<std::string> steps;
    for (const Port& p : e.ports().outputs) steps.push_back(e.follower(p.name));
    for (const std::string& f : steps) if (!f.empty()) e.line(f + "()");
}

void write_branch(Emit& e) {
    e.open("if " + e.in("condition") + " then");
    e.follow("true");
    if (e.leads_on("false")) {
        e.between("else");
        e.follow("false");
    }
    e.close("end");
}

void write_for_each(Emit& e) {
    const std::string body = e.follower("body"), index = e.local("i"), item = e.local("item");
    e.open("for " + index + ", " + item + " in ipairs(" + e.in("list") + " or {}) do");
    e.set("item", item);
    e.set("index", index);
    if (!body.empty()) e.line(body + "()");
    e.close("end");
    e.follow("completed");
}

void write_compare(Emit& e) {
    static const std::map<std::string_view, std::string_view> kOperators{{"ne", "~="}, {"lt", "<"}, {"le", "<="}, {"gt", ">"}, {"ge", ">="}};
    const auto op = kOperators.find(e.prop("op"));
    e.write("local ^result = ($a " + std::string(op == kOperators.end() ? "==" : op->second) + " $b)");
}

void write_math(Emit& e) {
    static const std::map<std::string_view, std::string_view> kForms{{"sub", "$a - $b"}, {"mul", "$a * $b"}, {"div", "$a / $b"}, {"mod", "$a % $b"},
                                                                     {"min", "math.min($a, $b)"}, {"max", "math.max($a, $b)"}, {"pow", "$a ^ $b"}};
    const auto form = kForms.find(e.prop("op"));
    const bool whole = e.prop("type") == "int" && e.prop("op") == "div";
    e.write("local ^result = " + std::string(whole ? "$a // $b" : form == kForms.end() ? "$a + $b" : form->second));
}

void write_round(Emit& e) {
    const std::string_view mode = e.prop("mode");
    e.write("local ^result = " + std::string(mode == "floor" ? "math.floor($value)" : mode == "ceil" ? "math.ceil($value)" : "math.floor($value + 0.5)"));
}

void write_get_field(Emit& e) {
    const std::string object = e.local("obj");
    e.line("local " + object + " = " + e.in("object"));
    e.line("local " + e.out("value") + " = " + object + " and " + lua_index(object, e.prop("field")));
}

// --- Templates --------------------------------------------------------------------------------------------

struct Piece {
    std::string text;
    bool hole = false;  // {name}
};

// None when malformed; "{{" and "}}" are braces.
std::optional<std::vector<Piece>> pieces(std::string_view s) {
    std::vector<Piece> out;
    std::string text;
    const auto flush = [&] { if (!text.empty()) out.push_back({std::exchange(text, {})}); };
    for (std::size_t i = 0; i < s.size(); i++) {
        const char c = s[i];
        if (c != '{' && c != '}') {
            text += c;
        } else if (i + 1 < s.size() && s[i + 1] == c) {
            text += c;
            i++;
        } else {
            const std::size_t end = c == '{' ? s.find('}', i) : std::string_view::npos;
            if (end == std::string_view::npos || !is_lua_identifier(s.substr(i + 1, end - i - 1))) return std::nullopt;
            flush();
            out.push_back({std::string(s.substr(i + 1, end - i - 1)), true});
            i = end;
        }
    }
    flush();
    return out;
}

Ports format_ports(const KindContext&, const GraphNode& n) {
    const auto parts = pieces(text_or(n, "template"));
    if (!parts) throw std::invalid_argument("the template is malformed");
    Ports out{{}, {data("text", kString)}};
    for (const Piece& p : *parts) if (p.hole && out.input(p.text) == nullptr) out.inputs.push_back(optional_input(p.text, kAny, "placeholder {" + p.text + "}"));
    return out;
}

std::vector<Problem> check_format(const KindContext&, const GraphNode& n) {
    std::vector<Problem> out;
    if (!pieces(text_or(n, "template"))) out.push_back({"INVALID_PROP", "malformed template: placeholders are {name}; write {{ and }} for braces"});
    return out;
}

void write_format(Emit& e) {
    const auto parts = pieces(e.prop("template"));
    if (!parts) throw std::invalid_argument("the template is malformed");
    std::string text;
    for (const Piece& p : *parts) text.append(text.empty() ? "" : " .. ").append(p.hole ? e.as_text(e.in(p.text)) : lua_quote(p.text));
    e.line("local " + e.out("text") + " = " + (text.empty() ? "\"\"" : text));
}

// --- Variables --------------------------------------------------------------------------------------------

PropSpec variable_name(std::string_view doc = "graph variable") { return required("variable", PropKind::kVariable, doc); }

PortType variable_type(const KindContext& ctx, const GraphNode& n) {
    const Param* v = ctx.variable(text_or(n, "variable"));
    return v == nullptr ? kAny : port_type(v->type);
}

std::vector<Problem> check_increment(const KindContext& ctx, const GraphNode& n) {
    std::vector<Problem> out;
    const Param* v = ctx.variable(text_or(n, "variable"));
    if (v != nullptr && v->type != ValueType::kInt && v->type != ValueType::kNumber) {
        out.push_back({"INVALID_PROP", "variable " + v->name + " is " + std::string(word(v->type)) + ", not int or number"});
    }
    return out;
}

NodeKind logic(std::string_view id, std::string_view title, std::string_view lua) {
    return {.id = id, .title = title, .category = "Logic", .ports = {{input("a", kBool, false), input("b", kBool, false)}, {data("result", kBool)}}, .lua = lua};
}

}  // namespace

std::vector<NodeKind> flow_kinds() {
    return {
        {.id = "ui:flow.branch", .title = "Branch", .category = "Flow", .doc = "Runs 'true' or 'false' depending on the condition.",
         .ports = {{exec(kExecIn), input("condition", kBool, false, "the test")}, {exec("true"), exec("false")}}, .write = write_branch, .owns_flow = true},
        {.id = "ui:flow.sequence", .title = "Sequence", .category = "Flow", .doc = "Runs each output in order; a wait inside one output delays the next.",
         .props = {optional("count", PropKind::kInt, 2, "number of outputs (2-16)")}, .resolve = sequence_ports, .write = write_sequence, .check = check_sequence, .owns_flow = true},
        {.id = "ui:flow.wait", .title = "Wait", .category = "Flow", .doc = "Waits the given UI time, then continues. Closing or reloading the screen ends the wait.",
         .ports = statement_ports({input("seconds", kNumber, 0.5, "delay in seconds")}), .lua = "ui.await(ui.sleep($seconds))", .latent = true},
        {.id = "ui:flow.for-each", .title = "For Each", .category = "Flow", .doc = "Runs 'body' once per list item, then 'completed'.",
         .ports = {{exec(kExecIn), data("list", kList, "the items")}, {exec("body"), exec("completed"), data("item", kAny, "the current item"), data("index", kInt, "1-based index")}},
         .write = write_for_each, .owns_flow = true},
    };
}

std::vector<NodeKind> value_kinds() {
    return {
        {.id = "ui:compare", .title = "Compare", .category = "Logic", .doc = "Compares a and b: eq, ne, lt, le, gt, ge.",
         .props = {choice("op", "eq", {"eq", "ne", "lt", "le", "gt", "ge"}, "comparison")},
         .ports = {{input("a", kAny, {}, "left"), input("b", kAny, {}, "right")}, {data("result", kBool)}}, .write = write_compare},
        logic("ui:logic.and", "And", "local ^result = ($a and $b) == true"),
        logic("ui:logic.or", "Or", "local ^result = ($a or $b) == true"),
        {.id = "ui:logic.not", .title = "Not", .category = "Logic", .ports = {{input("value", kBool, false)}, {data("result", kBool)}}, .lua = "local ^result = not $value"},
        {.id = "ui:select", .title = "Select", .category = "Logic", .doc = "'a' when the condition holds, else 'b'.",
         .ports = {{input("condition", kBool, false), input("a", kAny, {}), input("b", kAny, {})}, {data("value", kAny)}},
         .lua = "local ^value\nif $condition then ^value = $a else ^value = $b end"},
        {.id = "ui:is-set", .title = "Is Set", .category = "Logic", .doc = "True when the value is not nil.", .ports = {{optional_input("value", kAny)}, {data("result", kBool)}},
         .lua = "local ^result = $value ~= nil"},
        {.id = "ui:math", .title = "Math", .category = "Math", .doc = "a op b: add, sub, mul, div, mod, min, max, pow. With type int, division is floor division.",
         .props = {choice("op", "add", {"add", "sub", "mul", "div", "mod", "min", "max", "pow"}, "operation"), choice("type", "number", {"number", "int"}, "operand and result type")},
         .resolve = [](const KindContext&, const GraphNode& n) {
             const PortType t = text_or(n, "type") == "int" ? kInt : kNumber;
             return Ports{{input("a", t, 0), input("b", t, 0)}, {data("result", t)}};
         },
         .write = write_math,
         .check = [](const KindContext&, const GraphNode& n) {
             std::vector<Problem> out;
             if (text_or(n, "type") == "int" && text_or(n, "op") == "pow") out.push_back({"INVALID_PROP", "pow yields a number; use type number"});
             return out;
         }},
        {.id = "ui:math.round", .title = "Round", .category = "Math", .doc = "Number to integer: round (half up), floor or ceil.",
         .props = {choice("mode", "round", {"round", "floor", "ceil"}, "")}, .ports = {{input("value", kNumber, 0)}, {data("result", kInt)}}, .write = write_round},
        {.id = "ui:format", .title = "Format Text", .category = "Text", .doc = "Fills {name} placeholders of the template; {{ and }} are literal braces.",
         .props = {required("template", PropKind::kTemplate, "text with {name} placeholders")}, .resolve = format_ports, .write = write_format, .check = check_format},
        {.id = "ui:to-text", .title = "To Text", .category = "Text", .doc = "Any value as text (integral numbers without a decimal point).",
         .ports = {{optional_input("value", kAny)}, {data("text", kString)}}, .write = [](Emit& e) { e.line("local " + e.out("text") + " = " + e.as_text(e.in("value"))); }},
        {.id = "ui:object.get", .title = "Get Field", .category = "Data", .doc = "A field of an object (an action result, a signal argument); nil when absent.",
         .props = {required("field", PropKind::kIdent, "field name")}, .ports = {{optional_input("object", kObject)}, {data("value", kAny)}}, .write = write_get_field},
        {.id = "ui:data.read", .title = "Read Data", .category = "Data", .doc = "Host data at an absolute path, with its state (ready, loading, missing, failed).",
         .props = {required("path", PropKind::kDataPath, "absolute host data path")}, .ports = {{}, {data("value", kAny), data("state", kString)}},
         .lua = "local ^value, ^state = ui.read('path')"},
        {.id = "ui:variable.get", .title = "Get Variable", .category = "State", .props = {variable_name()},
         .resolve = [](const KindContext& ctx, const GraphNode& n) { return Ports{{}, {data("value", variable_type(ctx, n))}}; }, .lua = "local ^value = #variable"},
        {.id = "ui:variable.set", .title = "Set Variable", .category = "State", .props = {variable_name()},
         .resolve = [](const KindContext& ctx, const GraphNode& n) { return statement_ports({optional_input("value", variable_type(ctx, n), "new value")}); },
         .lua = "#variable = $value"},
        {.id = "ui:variable.increment", .title = "Increment Variable", .category = "State", .doc = "Adds 'by' (default 1) to a numeric variable.",
         .props = {variable_name("an int or number variable")},
         .resolve = [](const KindContext& ctx, const GraphNode& n) {
             const PortType t = variable_type(ctx, n);
             return statement_ports({input("by", t == kAny ? kNumber : t, 1, "amount")});
         },
         .lua = "#variable = (#variable or 0) + $by", .check = check_increment},
    };
}

}  // namespace mason::ui::author
