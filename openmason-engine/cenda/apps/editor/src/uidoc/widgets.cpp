#include "uidoc/widgets.hpp"

#include "uidoc/ui_document.hpp"
#include "vocabulary.hpp"

#include <algorithm>
#include <stdexcept>

namespace mason::editor::uidoc {

namespace {

using enum ui::ValueType;

// What the engine's widgets have of their own.
std::vector<Widget> built_in() {
    return {
        {"Box", 1, true, false, "Flex container with optional background"},
        {"Label", 1, false, true, "Text measured by the host font and placed by baseline; wraps with white-space (ui-text)",
         {{"text", kString, "", "Displayed text (the fallback when textKey is set)"},
          {"textKey", kString, {}, "Localized message key (ui-l10n)"},
          {"textArgs", kObject, {}, "Arguments of the localized message"},
          {"rich", kBool, false, "Interprets [color=#RRGGBB] [b] [i] [u] markup in the text (ui-text)"}}},
        {"Button", 1, true, false, "Pressable Masonry stone surface; content goes in children"},
        {"Image", 1, false, true, "SBT, OMT or sprite region; intrinsic size comes from the asset", {{"source", kAsset, {}, "Texture or sprite reference"}}},
        {"DrawProvider", 1, false, false, "Host immediate drawing inside the element's rect",
         {{"provider", kString, {}, "Host draw provider id"},
          {"params", kObject, {}, "Provider-specific parameters"},
          {"item", kString, {}, "Item shown by an item provider: objectId or numeric id"},
          {"count", kInt, {}, "Stack count shown by an item provider (drawn when above 1)"},
          {"stack", kObject, {}, "Whole slot record {objectId, count, state, durability}"}}},
        {"ScrollView", 1, true, false, "Clipped container whose content scrolls",
         {{"vertical", kBool, true, "Scrolls along y"},
          {"horizontal", kBool, false, "Scrolls along x"}}},
        {"TextField", 1, false, true, "Editable single- or multi-line text",
         {{"text", kString, "", "Current value"},
          {"placeholder", kString, "", "Shown while empty"},
          {"placeholderKey", kString, {}, "Localized placeholder key (ui-l10n)"},
          {"multiline", kBool, false, "Enter inserts a line break"},
          {"maxLength", kInt, -1, "Maximum length in user-perceived characters; -1 = none"},
          {"readOnly", kBool, false, "Selectable and copyable, not editable"},
          {"password", kBool, false, "Masks the value; copy and cut are refused"},
          {"inputFilter", kString, "any", "Characters accepted while typing and pasting", {"any", "ascii", "decimal", "digits", "identifier", "integer"}},
          {"pattern", kString, {}, "Regular expression the value must fully match to commit"},
          {"commitOnBlur", kBool, true, "Losing focus commits a valid value"}}},
        {"ListView", 1, true, false, "Rows built from a template, one per item of a bound collection",
         {{"items", kList, {}, "The collection; bind it with prop:items"},
          {"itemKey", kString, {}, "Identity field of items when the source is not a host collection; empty = by position"},
          {"itemHeight", kNumber, 0, "Fixed row height in logical px; > 0 virtualizes"},
          {"columns", kInt, 1, "Items per line; > 1 lays rows out as a wrapping grid (virtualized by lines)"},
          {"selectionMode", kString, "single", "Clicking a row selects it (:checked)", {"none", "single"}}}},
        {"Canvas", 1, false, false, "Surface drawn by its code-behind every frame (minigames)", {{"capacity", kInt, 32768, "Draw-command buffer size in floats"}}},
        {"Instance", 1, true, false, "Component instance container (Unity's TemplateContainer)"},
    };
}

Widget with_common(Widget w) {
    for (const WidgetProperty& p : common_properties()) {
        if (w.property(p.name) == nullptr) w.properties.push_back(p);
    }
    return w;
}

struct Table {
    std::vector<Widget> all;
    std::size_t built_in = 0;
    WidgetAliases aliases;
};

Table& table() {
    static Table t = [] {
        Table made;
        for (Widget& w : built_in()) made.all.push_back(with_common(std::move(w)));
        made.built_in = made.all.size();
        return made;
    }();
    return t;
}

void check(const Widget& w) {
    if (!w.type.contains(':') || !author::is_widget_type(w.type)) throw std::invalid_argument("a game widget is namespaced: " + w.type);
    if (w.version < 1) throw std::invalid_argument("descriptor version must be >= 1");
    for (const WidgetProperty& p : w.properties) {
        if (w.property(p.name) != &p) throw std::invalid_argument("duplicate property " + p.name + " on " + w.type);
        if (!w.problem(p.name, p.default_value).empty()) throw std::invalid_argument("default of " + p.name + " is not a valid " + std::string(ui::word(p.type)));
    }
}

}  // namespace

const WidgetProperty* Widget::property(std::string_view name) const {
    const auto at = std::ranges::find(properties, name, &WidgetProperty::name);
    return at == properties.end() ? nullptr : &*at;
}

std::string Widget::problem(std::string_view name, const ui::Value& value) const {
    const WidgetProperty& p = *property(name);
    return ui::property_problem(p.name, p.type, p.keywords, value);
}

const std::vector<Widget>& all_widgets() { return table().all; }

const Widget* find_widget(std::string_view type) {
    const Table& t = table();
    auto at = std::ranges::find(t.all, type, &Widget::type);
    if (at == t.all.end()) {
        if (const auto alias = t.aliases.find(type); alias != t.aliases.end()) at = std::ranges::find(t.all, alias->second, &Widget::type);
    }
    return at == t.all.end() ? nullptr : &*at;
}

bool accepts_children(std::string_view type) {
    const Widget* w = find_widget(type);
    return w != nullptr && w->accepts_children && type != kInstance;
}

const std::vector<WidgetProperty>& common_properties() {
    static const std::vector<WidgetProperty> all{
        {"focusable", kBool, {}, "Takes keyboard/controller focus (unset = the widget type decides)"},
        {"tabIndex", kInt, 0, "Tab order: positive values first (ascending), 0 in tree order, negative = skipped by Tab"},
        {"autofocus", kBool, false, "Receives focus when its scope opens"},
        {"navUp", kString, {}, "Element key focused by navigate-up"},
        {"navDown", kString, {}, "Element key focused by navigate-down"},
        {"navLeft", kString, {}, "Element key focused by navigate-left"},
        {"navRight", kString, {}, "Element key focused by navigate-right"},
        {"focusScope", kString, {}, "none, group, modal (traps focus, blocks lower input) or popup (dismissable)", {"group", "modal", "none", "popup"}},
        {"draggable", kBool, false, "Pointer drags start drag and drop"},
        {"tooltip", kString, {}, "Tooltip text"},
        {"tooltipKey", kString, {}, "Localized tooltip key (ui-l10n)"},
        {"role", kString, {}, "Semantic role (unset = from the widget type)",
         {"alert", "button", "cell", "checkbox", "dialog", "grid", "group", "heading", "image", "link", "list", "list-item", "menu", "menu-item", "none", "progress", "scroll-area",
          "slider", "status", "switch", "tab", "tab-list", "text", "text-field", "tooltip"}},
        {"accessibleName", kString, {}, "Accessible name (unset = derived from text content)"},
        {"accessibleDescription", kString, {}, "Accessible description"},
        {"accessibleValue", kString, {}, "Accessible value (unset = the widget's own value)"},
        {"status", kString, {}, "Status shown with a symbol, not colour alone", {"busy", "error", "info", "none", "success", "warning"}},
        {"actionHints", kObject, {}, "Controller/keyboard hints: {\"ui.submit\": \"Select\"}; glyphs follow the player's bindings"},
    };
    return all;
}

bool is_common_property(std::string_view name) { return std::ranges::find(common_properties(), name, &WidgetProperty::name) != common_properties().end(); }

const WidgetAliases& widget_aliases() { return table().aliases; }

void set_game_widgets(std::vector<Widget> widgets, const WidgetAliases& aliases) {
    for (Widget& w : widgets) {
        for (WidgetProperty& p : w.properties) std::ranges::sort(p.keywords);
        check(w);
        w = with_common(std::move(w));
    }
    for (const auto& [bare, type] : aliases) {
        if (bare.contains(':') || !type.contains(':')) throw std::invalid_argument("a widget alias maps a bare type to a namespaced one: " + bare + " -> " + type);
        if (author::supported_widget_version(bare) > 0) throw std::invalid_argument("widget alias " + bare + " shadows a built-in type");
    }
    Table& t = table();
    t.all.resize(t.built_in);
    for (Widget& w : widgets) {
        const auto same = std::ranges::find(t.all, w.type, &Widget::type);
        if (same == t.all.end()) t.all.push_back(std::move(w));
        else *same = std::move(w);
    }
    t.aliases = aliases;
    author::set_widget_aliases(aliases);
}

ui::Value widget_table() {
    ui::Array widgets;
    for (const Widget& w : all_widgets()) {
        ui::Array properties;
        for (const WidgetProperty& p : w.properties) {
            properties.push_back(ui::Object{{"name", p.name}, {"type", ui::word(p.type)}, {"default", p.default_value}, {"keywords", ui::Array(p.keywords.begin(), p.keywords.end())}});
        }
        widgets.push_back(ui::Object{{"type", w.type}, {"version", w.version}, {"acceptsChildren", w.accepts_children}, {"measured", w.measured},
                                     {"properties", std::move(properties)}, {"role", w.role}});
    }
    ui::Object aliases;
    for (const auto& [bare, type] : table().aliases) aliases.emplace_back(bare, type);
    return ui::Object{{"widgets", std::move(widgets)}, {"aliases", std::move(aliases)}};
}

void require_container(const ui::Node& parent, std::string_view slot) {
    const bool holds = slot.empty() ? accepts_children(parent.type) : parent.instance.has_value();
    if (!holds) throw Refused(parent.type + " '" + parent.id + "' cannot hold " + (slot.empty() ? "children" : "slot content"));
}

}  // namespace mason::editor::uidoc
