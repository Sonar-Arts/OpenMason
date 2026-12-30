#include "app/uidoc/history_panel.hpp"

#include "app/uidoc/panel_widgets.hpp"

namespace mason::editor::uiwork {

// The steps to redo, dim, over the state of now and the steps to undo; a click goes to that state.
void HistoryPanel::draw() {
    if (!ImGui::Begin(kTitle)) return ImGui::End();
    s_.note_focus();
    UiDocument* const doc = s_.doc();
    if (doc == nullptr) {
        widgets::empty_state("No document", "");
        return ImGui::End();
    }
    const std::vector<std::string> redo = doc->steps().redo_labels(), undo = doc->steps().undo_labels();
    int go = 0;  // steps to redo; negative: to undo
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    for (std::size_t i = redo.size(); i-- > 0;) {
        if (ImGui::Selectable((redo[i] + "##r" + std::to_string(i)).c_str())) go = static_cast<int>(i) + 1;
    }
    ImGui::PopStyleColor();
    const std::string now = doc->unsaved() ? "  (current, unsaved)" : "  (current, saved)";
    for (std::size_t i = 0; i < undo.size(); i++) {
        if (ImGui::Selectable((undo[i] + (i == 0 ? now : "") + "##u" + std::to_string(i)).c_str(), i == 0)) go = -static_cast<int>(i);
    }
    if (ImGui::Selectable(("Opened document" + (undo.empty() ? now : "") + "##open").c_str(), undo.empty())) go = -static_cast<int>(undo.size());
    for (; go > 0 && doc->history().redo(); go--) {}
    for (; go < 0 && doc->history().undo(); go++) {}
    ImGui::End();
}

}  // namespace mason::editor::uiwork
