#include "app/uidoc/details_target.hpp"

#include <algorithm>

namespace mason::editor::uiwork {

namespace {

fields::Maybe value_in(const ui::ValueMap& map, std::string_view name) {
    const auto it = map.find(name);
    return it == map.end() ? fields::Maybe() : it->second;
}

// What all of them have.
fields::Authored common(const std::vector<const ui::Node*>& nodes, ui::ValueMap ui::Node::*map, std::string_view name) {
    const fields::Maybe first = value_in(nodes.front()->*map, name);
    const bool same = std::ranges::all_of(nodes, [&](const ui::Node* n) { return value_in(n->*map, name) == first; });
    return same ? fields::Authored(first) : fields::Authored::differing();
}

}  // namespace

std::optional<DetailsTarget> DetailsTarget::of(Shared& s, const Keys& chosen) {
    UiDocument* const d = s.doc();
    if (d == nullptr || chosen.empty()) return std::nullopt;
    const std::string primary = chosen.back();
    DetailsTarget t{.doc = *d, .archive = d->shared_archive(), .keys = {}, .nodes = {}, .inside = override_target(primary), .overridden = nullptr, .element = s.element(primary), .shown = {}, .trace = {}};
    if (t.element) {
        t.shown = t.element.style();
        t.trace = s.screen()->trace(t.element);
    }
    const ui::Node& root = *t.archive->document.root;
    if (t.inside) {
        t.keys = {primary};
        const ui::Node* const instance = find(root, t.inside->instance);
        if (instance != nullptr && instance->instance) t.overridden = override_of(*instance->instance, t.inside->target);
        return t;
    }
    t.keys = document_nodes(chosen);
    for (const std::string& key : t.keys) {
        if (const ui::Node* const n = find(root, key)) t.nodes.push_back(n);
    }
    return t.nodes.empty() ? std::nullopt : std::optional(std::move(t));
}

std::string DetailsTarget::type() const {
    if (internal()) return element ? element.type() : "?";
    const std::string& first = nodes.front()->type;
    return std::ranges::all_of(nodes, [&](const ui::Node* n) { return n->type == first; }) ? first : "";
}

const Widget* DetailsTarget::widget() const { return find_widget(type()); }

fields::Authored DetailsTarget::style(std::string_view property) const {
    if (!internal()) return common(nodes, &ui::Node::style, property);
    return overridden != nullptr ? value_in(overridden->style, property) : std::nullopt;
}

fields::Maybe DetailsTarget::effective(std::string_view property) const {
    const ui::Value* const v = shown.get(property);
    return v != nullptr ? fields::Maybe(*v) : std::nullopt;
}

std::string DetailsTarget::origin(std::string_view property) const {
    const auto it = trace.winners.find(property);
    if (it == trace.winners.end()) return shown.get(property) == nullptr ? "default" : "inherited from the parent";
    switch (it->second.layer) {
        case StyleTrace::Layer::rule: {
            const StyleTrace::Rule& r = trace.rules[static_cast<std::size_t>(it->second.rule)];
            return "rule " + r.selector + "  (" + r.sheet + ")";
        }
        case StyleTrace::Layer::inline_style: return "inline style";
        case StyleTrace::Layer::override_style: return "instance override";
        case StyleTrace::Layer::binding: return "binding";
        case StyleTrace::Layer::local: return "script";
        case StyleTrace::Layer::animation: return "animation";
    }
    return "";
}

std::string DetailsTarget::keyword(std::string_view property, const char* fallback) const {
    const fields::Authored a = style(property);
    const fields::Maybe v = a.value ? a.value : effective(property);
    return v && v->string() != nullptr ? *v->string() : fallback;
}

Command DetailsTarget::set_style(const std::string& property, const fields::Maybe& value) const {
    return set_style(Declarations{{property, value}}, (value ? "Set " : "Reset ") + property);
}

Command DetailsTarget::set_style(const Declarations& declarations, std::string label) const {
    return internal() ? override_style(keys.front(), declarations, std::move(label)) : uidoc::set_style(keys, declarations, std::move(label));
}

fields::Authored DetailsTarget::prop(std::string_view name) const {
    if (!internal()) return common(nodes, &ui::Node::props, name);
    return overridden != nullptr ? value_in(overridden->props, name) : std::nullopt;
}

fields::Maybe DetailsTarget::effective_prop(const std::string& name) const { return element ? fields::Maybe(element.prop(name)) : std::nullopt; }

Command DetailsTarget::set_prop(const std::string& name, const fields::Maybe& value) const {
    return internal() ? override_prop(keys.front(), name, value) : uidoc::set_prop(keys, name, value);
}

bool DetailsTarget::bound(const std::string& target) const {
    if (internal()) return element && element.bound(target);
    return std::ranges::any_of(nodes, [&](const ui::Node* n) { return binding(*n, target) != nullptr; });
}

}  // namespace mason::editor::uiwork
