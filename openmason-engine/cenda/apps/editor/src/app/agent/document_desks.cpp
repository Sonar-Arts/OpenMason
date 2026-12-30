#include "app/agent/document_desks.hpp"

#include "app/editor.hpp"

namespace mason::editor {

fs::path project_folder(const Editor& editor) { return editor.session().is_open() ? editor.session().root() : fs::path(); }

bool somebody_drags(Editor& editor, std::string_view workspace) {
    return !editor.in_hub() && editor.workspaces().in_use() == workspace && ImGui::IsAnyItemActive() && ImGui::IsMouseDown(ImGuiMouseButton_Left);
}

void bring_forward(Editor& editor, std::string_view workspace) {
    editor.leave_hub();
    editor.workspaces().open(workspace);
}

}  // namespace mason::editor
