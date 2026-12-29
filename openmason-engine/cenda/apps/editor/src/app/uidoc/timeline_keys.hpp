// The field for the value of a key, by what its track animates. Java: TimelineKeyFields.
#pragma once

#include "app/uidoc/shared.hpp"
#include "app/uidoc/value_fields.hpp"

namespace mason::editor::uiwork {

// `target`: "style:opacity", "prop:value". `widget`: of the element, null when there is none.
fields::Result key_field(const Shared& s, const std::string& id, std::string_view target, const ui::Value& value, const Widget* widget, const author::Archive& doc, float width);
// What a track can animate: the style properties, then those of the widget, each by name.
std::vector<std::string> animatable(const Widget* widget);  // null: unknown

}  // namespace mason::editor::uiwork
