// Commands over clips and state machines. What renames a clip renames it in the machines and graph nodes that play it, too; Lua is
// never rewritten.
#pragma once

#include "uidoc/clip_edits.hpp"
#include "uidoc/ui_document.hpp"

namespace mason::editor::uidoc {

Command add_clip(const std::string& id, double duration);
using ClipEdit = std::function<ui::Clip(const ui::Clip&)>;  // clip_edits.hpp; what it throws refuses the command
Command edit_clip(std::string label, const std::string& id, const std::string& merge_key, ClipEdit edit);  // merge_key "": a step of its own
Command remove_clip(const std::string& id);  // not one that a state machine plays
Command rename_clip(const std::string& id, const std::string& new_id);

// With one state, "normal". `element`: whose states an interaction machine follows; empty: none.
Command add_state_machine(const std::string& id, bool interaction, const std::string& element);
Command put_state_machine(const ui::StateMachine& m, const std::string& merge_key);
Command remove_state_machine(const std::string& id);

}  // namespace mason::editor::uidoc
