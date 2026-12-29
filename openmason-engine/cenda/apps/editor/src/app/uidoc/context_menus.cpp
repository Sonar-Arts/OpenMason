#include "app/uidoc/context_menus.hpp"

#include "app/uidoc/hierarchy_panel.hpp"
#include "uidoc/override_commands.hpp"

namespace mason::editor::uiwork {

namespace {

// Of what is chosen when it is one element.
void one_element(Shared& s, const std::string& key) {
    ImGui::Separator();
    if (Stage* const stage = s.stage(); stage != nullptr && ImGui::BeginMenu("Force State")) {
        const Names forced = stage->forced_states(key);
        for (const char* const state : {"hover", "active", "focus", "focus-visible", "checked", "disabled", "invalid"}) {
            const bool on = forced.contains(state);
            if (ImGui::MenuItem((std::string(":") + state).c_str(), "", on)) stage->force_state(key, state, !on);
        }
        ImGui::EndMenu();
    }
    if (const std::optional<OverrideTarget> t = override_target(key)) {
        const ui::Node* const n = s.node(t->instance);
        const bool overridden = n != nullptr && n->instance && !overrides_under(*n->instance, t->target).empty();
        if (ImGui::MenuItem("Select Instance")) s.doc()->select({t->instance});
        if (ImGui::MenuItem("Reset Overrides", "", false, overridden)) s.run(reset_override(key));
    }
    DocumentView& view = *s.view();
    if (ImGui::MenuItem(view.hidden.contains(key) ? "Show in Designer" : "Hide in Designer")) toggle_hidden(s, key);
    const bool locked = view.locked.contains(key);
    if (ImGui::MenuItem(locked ? "Unlock" : "Lock")) {
        if (locked) view.locked.erase(key);
        else view.locked.insert(key);
    }
    if (ImGui::MenuItem("Copy ID")) ImGui::SetClipboardText(key.c_str());
}

}  // namespace

void element_menu(Shared& s) {
    UiDocument* const doc = s.doc();
    if (doc == nullptr) return;
    const Keys chosen = doc->selection(), nodes = document_nodes(chosen);
    const bool inner_only = !chosen.empty() && nodes.empty(), only_root = nodes.size() == 1 && nodes.front() == doc->root().id, movable = !nodes.empty() && !only_root;
    const auto item = [&](const char* label, std::string_view command, bool enabled = true) { return ImGui::MenuItem(label, s.shortcut(command).c_str(), false, enabled); };

    if (ImGui::BeginMenu("Add Child", !inner_only)) {
        for (const Widget& w : all_widgets()) {
            if (w.type == kInstance || w.type.contains(':')) continue;  // from the palette only
            if (ImGui::MenuItem(w.type.c_str())) s.add(w.type);
        }
        ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Wrap With", movable)) {
        for (const char* const type : {"Box", "Button", "ScrollView"}) {
            if (ImGui::MenuItem(type)) s.wrap_selection(type);
        }
        ImGui::EndMenu();
    }
    ImGui::Separator();
    if (item("Cut", "ui.cut", movable)) s.cut_selection();
    if (item("Copy", "ui.copy", movable)) s.copy_selection();
    if (item("Paste", "ui.paste", s.can_paste())) s.paste();
    if (item("Duplicate", "ui.duplicate", movable)) s.duplicate_selection();
    if (item(inner_only ? "Reset to Component Source" : "Delete", "ui.delete", inner_only || movable)) s.delete_selection();
    ImGui::Separator();
    if (item("Rename", "ui.rename", nodes.size() == 1)) {
        s.rename = nodes.front();
        s.focus = HierarchyPanel::kTitle;
    }
    if (ImGui::BeginMenu("Arrange", movable)) {
        if (ImGui::MenuItem("Bring to Front")) s.reorder_selection(Shared::kToFront);
        if (item("Bring Forward", "ui.forward")) s.reorder_selection(1);
        if (item("Send Backward", "ui.backward")) s.reorder_selection(-1);
        if (ImGui::MenuItem("Send to Back")) s.reorder_selection(Shared::kToBack);
        ImGui::EndMenu();
    }
    if (item("Select Parent", "ui.select_parent", !chosen.empty() && !only_root)) s.select_parent();
    if (item("Frame Selection", "ui.frame", !chosen.empty())) s.frame_selection = true;
    if (chosen.size() == 1) one_element(s, chosen.front());
}

void toggle_hidden(Shared& s, const std::string& key) {
    if (s.doc() == nullptr) return;
    Names& hidden = s.view()->hidden;
    if (hidden.erase(key) == 0) hidden.insert(key);
    s.stage()->hide(hidden);
}

}  // namespace mason::editor::uiwork
