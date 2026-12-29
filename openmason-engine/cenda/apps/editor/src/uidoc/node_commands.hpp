// Commands over the elements of a document: create, delete, move, duplicate, wrap, rename, and the fields of one. They take what is
// chosen as keys, and act on the document's own nodes among them: what is inside a component is changed by override_commands.hpp.
#pragma once

#include "uidoc/ui_document.hpp"
#include "uidoc/widgets.hpp"

namespace mason::editor::uidoc {

inline Place end_of(std::string parent) { return {std::move(parent), "", kLast}; }
inline Place child_at(std::string parent, int index) { return {std::move(parent), "", index}; }

Keys document_nodes(const Keys& keys);  // without those inside components

// A new element, which is chosen. `init` may fill it in.
Command create_node(const std::string& type, const Place& at, const Change& init = {});
Command insert_node(std::string label, NodePtr node, const Place& at);  // none of its ids may be there
Command delete_nodes(const Keys& keys);

// In the order of the document, with their ids. `target.index` counts as the list is before the move.
Command move_nodes(const Keys& keys, const Place& target);
Command reorder(const std::string& id, int delta);  // among its siblings: also what is painted on top
Command reorder_to_end(const std::string& id, bool to_front);

Command duplicate(const Keys& keys);  // each copy behind its original, with ids and names of its own
Command wrap(const Keys& keys, const std::string& type);  // siblings, in a new container

// "" takes the name away. Selectors in the document's own sheets follow.
Command rename_node(const std::string& id, const std::string& new_name);
Command set_prop(const Keys& ids, const std::string& prop, const std::optional<ui::Value>& value);  // none: resets it

// In the order they are listed in; none (or null) removes one.
using Declarations = std::vector<std::pair<std::string, std::optional<ui::Value>>>;
Command set_style(const Keys& ids, const Declarations& declarations, std::string label);
Command set_style(const Keys& ids, const std::string& property, const std::optional<ui::Value>& value);
void declare(ui::ValueMap& style, const Declarations& declarations);
std::string merge_key(const Declarations& declarations);  // "width,height"

Command set_classes(const std::string& id, const std::vector<std::string>& classes);
Command set_data_source(const std::string& id, const std::string& path);  // "": none
Command set_binding(const std::string& id, const std::string& target, const std::optional<ui::Binding>& binding);  // none: removes it

}  // namespace mason::editor::uidoc
