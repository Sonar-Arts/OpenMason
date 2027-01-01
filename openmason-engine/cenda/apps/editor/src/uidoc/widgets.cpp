#include "uidoc/widgets.hpp"

#include "uidoc/ui_document.hpp"

namespace mason::editor::uidoc {

bool accepts_children(std::string_view type) {
    const Widget* w = find_widget(type);
    return w != nullptr && w->accepts_children && type != kInstance;
}

void require_container(const ui::Node& parent, std::string_view slot) {
    const bool holds = slot.empty() ? accepts_children(parent.type) : parent.instance.has_value();
    if (!holds) throw Refused(parent.type + " '" + parent.id + "' cannot hold " + (slot.empty() ? "children" : "slot content"));
}

}  // namespace mason::editor::uidoc
