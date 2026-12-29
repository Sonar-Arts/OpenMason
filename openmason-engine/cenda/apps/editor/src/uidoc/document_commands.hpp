// Commands over the other parts of a document: its manifest, the contract of a component, sheets and rules, scripts, graphs and the
// assets it depends on.
#pragma once

#include "uidoc/ui_document.hpp"

namespace mason::editor::uidoc {

Command set_display_name(const std::string& name);

// --- The contract of a component -------------------------------------------------------------------------------
// One with that name is redefined in its place. Only documents that are components have any.

// `index`: its place in the inspector; negative: where it is, or last.
Command set_component_param(const std::string& name, ui::ValueType type, const std::optional<ui::Value>& default_value, int index = -1);
Command remove_component_param(const std::string& name);
Command set_component_event(const std::string& name, const std::vector<ui::Param>& args);
Command remove_component_event(const std::string& name);
Command set_component_slot(const std::string& name, const std::string& host);  // what is put there goes behind the host's own children
Command remove_component_slot(const std::string& name);

// A contract of the host (or a draw provider) the document needs; without a version it does no longer.
Command set_host_requirement(bool provider, const std::string& id, std::optional<int> version, bool optional);

// --- Style sheets ----------------------------------------------------------------------------------------------
// Inside the document. A shared one (its id is that of a dependency) can only be attached; it is edited in its own file.

Command add_style_sheet(const std::string& id);  // attached last: it wins
Command attach_style_sheet(const std::string& id, bool on);
Command move_style_sheet(const std::string& id, int delta);
Command add_rule(const std::string& sheet, const std::string& selector, const ui::ValueMap& style = {});
Command remove_rule(const std::string& sheet, int index);
Command move_rule(const std::string& sheet, int index, int delta);
Command set_rule_selector(const std::string& sheet, int index, const std::string& selector);
Command set_rule_declaration(const std::string& sheet, int index, const std::string& property, const std::optional<ui::Value>& value);
Command set_rule_transition(const std::string& sheet, int index, const std::string& property, const std::optional<ui::Transition>& transition);
Command set_variable(const std::string& sheet, const std::string& name, const std::optional<ui::Value>& value);  // "--accent"

// --- Scripts and graphs ----------------------------------------------------------------------------------------

Command set_code_behind(const std::string& module);  // a script of the document or a dependency; "": none
Command set_script(const std::string& id, const std::string& source);
Command create_code_behind(const std::string& id, const std::string& source);

// Takes over the graphs, their annotations, and the scripts and code-behind that changed in `edited`, a copy that started from `base`.
// What changed in the document meanwhile stays; a script both changed refuses the whole. Without a base: all of the copy's.
Command replace_graphs(const author::Archive& edited, ArchivePtr base = nullptr);

Command put_clip(const ui::Clip& clip);  // see animation_commands.hpp for the rest

// --- Dependencies ----------------------------------------------------------------------------------------------

Command ensure_dependency(const author::Dependency& row);  // one that is there stays as it is
void ensure(Edit& e, const author::Dependency& row, const author::Bytes* embedded = nullptr);
// A use of the component, with the rows it needs.
Command add_instance(const std::string& component, const std::vector<author::Dependency>& rows, const Place& at);
// Embed, extract, relink, rename: with the files of the project they write.
Command asset_edit(author::AssetEdit edit);

}  // namespace mason::editor::uidoc
