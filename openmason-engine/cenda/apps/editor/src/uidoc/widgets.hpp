// The widgets a document can be made of (native/ui_host, shared with libmason_paint), as an editor puts elements into each other.
#pragma once

#include "ui_host/widgets.hpp"
#include "uidoc/tree.hpp"

namespace mason::editor::uidoc {

using ui::host::Widget, ui::host::WidgetAliases, ui::host::WidgetProperty;
using ui::host::all_widgets, ui::host::common_properties, ui::host::find_widget, ui::host::is_common_property, ui::host::set_game_widgets, ui::host::widget_aliases, ui::host::widget_table;

bool accepts_children(std::string_view type);  // not an Instance: that has slots
// Throws Refused unless elements can be put there.
void require_container(const ui::Node& parent, std::string_view slot);

}  // namespace mason::editor::uidoc
