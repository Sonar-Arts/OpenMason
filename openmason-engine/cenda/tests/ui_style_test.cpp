// The document reader and the cascade: precedence, scopes, variables, inheritance, invalidation reach.
#include "style.hpp"

#include <cstdio>
#include <stdexcept>

using namespace mason::ui;

namespace {
int failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); ++failures; } } while (0)

std::vector<Diagnostic> found;
const Report report = [](Diagnostic d) { found.push_back(std::move(d)); };

Value rule(const char* selector, Object style) { return Object{{"selector", selector}, {"style", std::move(style)}}; }

std::shared_ptr<const CompiledSheet> sheet(Array rules, Object variables = {}) {
    return std::make_shared<const CompiledSheet>("s", read_sheet(Object{{"id", "s"}, {"variables", std::move(variables)},
        {"customStates", Array{"selected"}}, {"rules", std::move(rules)}}), report);
}

std::string problem(const char* selector) {
    try { parse_selectors(selector, {"selected"}); } catch (const std::invalid_argument& e) { return e.what(); }
    return "";
}
}  // namespace

int main() {
    Styled root{.type = "Box", .name = "menu"}, row{.parent = &root, .type = "Box", .classes = {"row"}}, label{.parent = &row, .type = "Label", .name = "title", .classes = {"big"}};

    // Specificity beats order; the rank beats specificity; layers beat sheets.
    const std::vector<SheetBinding> sheets{
        {sheet({rule("#title", {{"width", 1}}), rule("Label", {{"width", 2}, {"height", 2}, {"color", "var(--ink)"}}), rule(".row > Label, .row", {{"left", 3}})}, {{"--ink", "#102030"}}), kThemeRank, 0},
        {sheet({rule("Label", {{"height", 9}}), rule(".row:hover .big", {{"top", 5}}), rule("Label:selected", {{"top", 6}})}), kDocumentRank, 0}};
    const ComputedStyle root_style = cascade(root, sheets, {}, {}, "menu", report).inheriting({});
    const ValueMap inline_style{{"opacity", 0.5}, {"font-size", "12dpx"}};
    const auto style = [&] { return cascade(label, sheets, {&inline_style}, root_style, "title", report); };
    ComputedStyle s = style();
    CHECK(s.number("width", 0) == 1 && s.number("height", 0) == 9 && s.number("left", 0) == 3 && s.get("top") == nullptr);
    CHECK(s.color("color", 0) == 0xFF102030u && s.length("font-size").px(3, 0) == 12);
    row.states.insert("hover");
    CHECK(style().number("top", 0) == 5);
    label.states.insert("selected");
    CHECK(style().number("top", 0) == 5);  // (0,3,0) over (0,1,1)
    row.states.clear();
    CHECK(style().number("top", 0) == 6);
    CHECK(found.empty());

    // Inheritance and what a change costs.
    ComputedStyle parent;
    parent.values = {{"color", "#FFFFFF"}, {"width", 5}, {"visibility", "hidden"}};
    const ComputedStyle child = ComputedStyle{}.inheriting(parent);
    CHECK(child.hidden() && child.get("width") == nullptr && child.changes(ComputedStyle{}) == (kInherited | kSubtreePaint));
    CHECK(parent.changes(child) == kLayout);

    // Bad values are reported and dropped, never guessed.
    const ValueMap bad{{"display", "block"}, {"opacity", 2}, {"color", "var(--nope)"}, {"rotate", "3dpx"}, {"--a", "var(--b)"}, {"--b", "var(--a)"}};
    s = cascade(root, {}, {&bad}, {}, "k", report);
    CHECK(s.values.empty() && s.customs.empty() && found.size() == 6);
    CHECK(found[0].code == "VARIABLE_CYCLE" && found[2].message == "color: var(--nope) is not defined");
    CHECK(found[3].message == "display: expected one of [flex, none]" && found[5].message == "rotate: device pixels (\"Ndpx\") are not allowed here");

    // Selector errors keep the wording of UiSelectors.
    CHECK(problem("").ends_with("empty selector") && problem("Label >").ends_with("ends with a combinator"));
    CHECK(problem("Label:nope").ends_with("unknown pseudo-state ':nope' (declare it in customStates)"));
    CHECK(problem(".a$").ends_with("unexpected '$' at 2") && problem(".").ends_with("incomplete selector at 0"));
    CHECK(problem("Label.a#b:selected > * .c, .d").empty());

    // A scoped sheet stays in its subtree; reach follows where selectors test a name.
    CHECK((SheetBinding{sheets[0].sheet, 0, 0, &row}.applies(label)) && !(SheetBinding{sheets[0].sheet, 0, 0, &row}.applies(root)));
    const SelectorUse use(sheets);
    CHECK(use.of_class("big") == SelectorUse::Reach::kSelf && use.of_class("row") == SelectorUse::Reach::kSubtree && use.of_class("x") == SelectorUse::Reach::kNone);
    CHECK(use.of_state("hover") == SelectorUse::Reach::kSubtree && use.of_state("disabled") == SelectorUse::Reach::kNone);

    // Documents.
    const auto doc = read_document(Object{{"id", "d"}, {"kind", "component"}, {"document", Object{{"root", Object{{"id", "r"}, {"type", "Box"},
        {"bindings", Array{Object{{"target", "prop:text"}, {"path", ".items[1].name"}, {"mode", "once"}}}}, {"children", Array{Object{{"id", "c"}, {"type", "Label"}}}}}},
        {"component", Object{{"params", Array{Object{{"name", "p"}, {"type", "int"}, {"default", 3}}}}}}}}});
    CHECK(doc->is_component && doc->root->children.size() == 1 && doc->root->bindings[0].mode == BindingMode::kOnce);
    CHECK(doc->component->params[0].type == ValueType::kInt && *doc->component->params[0].default_value->number() == 3);
    const Value data(Object{{"items", Array{1, Object{{"name", "x"}}}}});
    CHECK(*eval_path(&data, ".items[1].name")->string() == "x" && eval_path(&data, ".items[2]") == nullptr && eval_path(&data, "items") == nullptr && eval_path(&data, ".") == &data);
    const Easing in_out{.curve = Easing::Curve::kInOut}, line{.bezier = std::array{0.3, 0.3, 0.6, 0.6}};
    CHECK(in_out.apply(0.5f) == 0.5f && in_out.apply(2.0f) == 1.0f && line.apply(1.0f) == 1.0f);
    CHECK(line.apply(0.37f) > 0.3699f && line.apply(0.37f) < 0.3701f);

    if (failures == 0) std::puts("ui_style: ok");
    return failures == 0 ? 0 : 1;
}
