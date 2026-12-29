// The widgets a document can be made of, with what an inspector shows of them: the engine's own and those of the game. A list of names
// and versions is in the file format (vocabulary.hpp); the runtime gets this table from here.
#pragma once

#include "uidoc/tree.hpp"

namespace mason::editor::uidoc {

struct WidgetProperty {
    std::string name;
    ui::ValueType type = ui::ValueType::kString;
    ui::Value default_value = {};  // null: none
    std::string description = {};
    std::vector<std::string> keywords = {};  // of a string that is one of these, sorted; empty: any
};

struct Widget {
    std::string type;
    int version = 1;
    bool accepts_children = false;
    bool measured = false;  // text and pictures have a size of their own
    std::string description = {};
    std::vector<WidgetProperty> properties = {};  // in the order of the inspector
    std::string role = "none";  // for accessibility, when an element sets none; a game's

    const WidgetProperty* property(std::string_view name) const;  // null: it has none
    // Why `value` cannot be the property, which there has to be. Empty when it can.
    std::string problem(std::string_view name, const ui::Value& value) const;
};

using WidgetAliases = std::map<std::string, std::string, std::less<>>;  // bare name in old documents -> namespaced type

// The engine's, then the game's.
const std::vector<Widget>& all_widgets();
const Widget* find_widget(std::string_view type);  // by its type or an old name; null: unknown. Valid until the game's change
bool accepts_children(std::string_view type);  // not an Instance: that has slots

const WidgetAliases& widget_aliases();         // the old names of the game's

// Properties every widget has (focus, navigation, tooltip, accessibility). They are appended to those of a game's widget.
const std::vector<WidgetProperty>& common_properties();
bool is_common_property(std::string_view name);

// In place of those of the game before, for the whole editor (the file format learns of the aliases, too). From the thread of the
// window. Throws std::invalid_argument when a widget is not namespaced, lists a property twice or has a default that does not fit.
void set_game_widgets(std::vector<Widget> widgets, const WidgetAliases& aliases = {});

// {widgets: [...], aliases: {...}} as an instance is created with (mason/ui.h).
ui::Value widget_table();

// Throws Refused unless elements can be put there.
void require_container(const ui::Node& parent, std::string_view slot);

}  // namespace mason::editor::uidoc
