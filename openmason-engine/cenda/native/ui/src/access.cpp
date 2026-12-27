#include "access.hpp"

#include <algorithm>
#include <iterator>
#include <utility>

namespace mason::ui {

namespace {

std::string localized(const Element& e, const Localizer& l10n, std::string_view key_property, std::string_view plain_property) {
    const std::string_view key = e.text(key_property), plain = e.text(plain_property);
    if (key.empty()) return std::string(plain);
    if (!l10n.has(key)) {
        e.owner.report({Diagnostic::Severity::kWarning, "MISSING_TEXT_KEY", e.key,
            "no message " + std::string(key) + " for " + l10n.locale()});
    }
    return l10n.text(key, e.prop("textArgs"), plain);
}

bool modal(const Element& e) { return e.text("focusScope") == "modal"; }

// The visible labels in and below `e`, joined by spaces.
void collect_labels(const Element& e, const Localizer& l10n, std::string& out) {
    if (!e.visible()) return;
    if (e.is("Label")) {
        const std::string text = label_text(e, l10n);
        if (!text.empty()) out += (out.empty() ? "" : " ") + text;
    }
    for (const ElementPtr& c : e.children) collect_labels(*c, l10n, out);
}

std::string description(const Element& e, const Localizer& l10n) {
    const std::string_view own = e.text("accessibleDescription");
    if (!own.empty()) return std::string(own);
    return e.prop("accessibleName").string() != nullptr ? tooltip_text(e, l10n) : "";
}

std::string value(const Element& e) {
    if (const std::string* own = e.prop("accessibleValue").string()) return *own;
    if (!e.is("TextField")) return {};
    const std::string_view text = e.text("text");
    if (!e.flag("password")) return std::string(text);
    const auto characters = std::ranges::count_if(text, [](char c) { return (static_cast<unsigned char>(c) & 0xC0) != 0x80; });
    return std::string(static_cast<std::size_t>(characters), '*');
}

std::vector<std::string> states(const Element& e, const Element* focused) {
    const bool* focusable = e.prop("focusable").boolean();
    const std::string* status = e.prop("status").string();
    std::vector<std::string> out;
    const auto add = [&](bool on, std::string state) { if (on) out.push_back(std::move(state)); };
    add(focusable != nullptr ? *focusable : e.is("Button") || e.is("TextField"), "focusable");
    add(&e == focused, "focused");
    add(!e.enabled_in_hierarchy(), "disabled");
    add(e.has_state("checked"), "checked");
    add(e.has_state("invalid"), "invalid");
    add(e.flag("readOnly"), "read-only");
    add(modal(e), "modal");
    if (status != nullptr) add(*status != "none", "status:" + *status);
    return out;
}

void build(const Element& e, const Localizer& l10n, const Element* focused, const Glyph& glyph, std::vector<AccessibleNode>& out) {
    if (e.collapsed()) return;
    std::vector<AccessibleNode> children;
    for (const ElementPtr& c : e.children) build(*c, l10n, focused, glyph, children);  // a hidden element can have visible ones
    AccessibleNode node{e.key, accessible_role(e), {}, {}, {}, {}, e.rect, {}, {}};
    if (e.visible()) node.name = accessible_name(e, l10n);
    if (!e.visible() || (node.role == "none" && node.name.empty() && !modal(e))) {
        std::ranges::move(children, std::back_inserter(out));
        return;
    }
    node.description = description(e, l10n);
    node.value = value(e);
    node.states = states(e, focused);
    if (const Object* hints = e.prop("actionHints").object()) {
        for (const auto& [action, label] : *hints) {
            const std::optional<std::string> key = label.string() == nullptr ? std::nullopt : glyph(action);
            if (key) node.hints.push_back(*key + ": " + *label.string());
        }
    }
    node.children = std::move(children);
    out.push_back(std::move(node));
}

}  // namespace

std::string label_text(const Element& e, const Localizer& l10n) { return localized(e, l10n, "textKey", "text"); }
std::string tooltip_text(const Element& e, const Localizer& l10n) { return localized(e, l10n, "tooltipKey", "tooltip"); }
std::string placeholder_text(const Element& e, const Localizer& l10n) { return localized(e, l10n, "placeholderKey", "placeholder"); }

std::string accessible_role(const Element& e) {
    static constexpr std::pair<std::string_view, const char*> kRoles[] = {{"Button", "button"}, {"Label", "text"}, {"Image", "image"},
        {"TextField", "text-field"}, {"ScrollView", "scroll-area"}, {"ListView", "list"}};
    const std::string_view own = e.text("role");
    if (!own.empty()) return std::string(own);
    if (modal(e)) return "dialog";
    const auto it = std::ranges::find_if(kRoles, [&](const auto& r) { return e.is(r.first); });
    return it != std::end(kRoles) ? it->second : "none";
}

std::string accessible_name(const Element& e, const Localizer& l10n) {
    static constexpr std::string_view kNamedByLabels[] = {"button", "link", "tab", "list-item", "menu-item", "checkbox", "switch"};
    const std::string_view own = e.text("accessibleName");
    if (!own.empty()) return std::string(own);
    if (e.is("Label")) return label_text(e, l10n);
    std::string name;
    if (std::ranges::find(kNamedByLabels, accessible_role(e)) != std::end(kNamedByLabels)) collect_labels(e, l10n, name);
    if (name.empty() && e.is("TextField")) name = placeholder_text(e, l10n);
    return name.empty() ? tooltip_text(e, l10n) : name;
}

AccessibleNode accessibility_tree(const Instance& ui, const Localizer& l10n, const Element* focused, const Glyph& glyph) {
    std::vector<AccessibleNode> top;
    build(ui.root(), l10n, focused, glyph, top);
    if (top.size() == 1) return std::move(top.front());
    return {"", "group", {}, {}, {}, {}, ui.root().rect, {}, std::move(top)};
}

}  // namespace mason::ui
