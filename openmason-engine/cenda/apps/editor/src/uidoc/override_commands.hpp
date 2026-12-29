// What a document changes of a component it uses: the parameters of the instance, and overrides of the elements inside. Those are
// addressed by their keys ("quit/button"). Without its override an element is as in the component again.
#pragma once

#include "uidoc/node_commands.hpp"

namespace mason::editor::uidoc {

struct OverrideTarget {
    std::string instance, target;  // the node of the document, and the path inside ("inner/leaf" through nested instances)
};
std::optional<OverrideTarget> override_target(std::string_view key);  // none for the document's own nodes

Command set_param(const std::string& instance, const std::string& param, const std::optional<ui::Value>& value);  // none: resets it
Command override_prop(const std::string& key, const std::string& prop, const std::optional<ui::Value>& value);    // none: resets it
Command override_style(const std::string& key, const Declarations& declarations, std::string label);
Command override_classes(const std::string& key, const std::vector<std::string>& add, const std::vector<std::string>& remove);
Command reset_override(const std::string& key);  // all of it

// Those of the element `prefix` and of what is inside it; "": all.
std::vector<ui::Override> overrides_under(const ui::ComponentUse& use, std::string_view prefix);

}  // namespace mason::editor::uidoc
