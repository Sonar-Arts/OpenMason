// What the desks of the workspaces with documents have of the editor.
#pragma once

#include "core/files.hpp"

#include <string_view>

namespace mason::editor {

class Editor;

fs::path project_folder(const Editor& editor);  // empty: none is open
bool somebody_drags(Editor& editor, std::string_view workspace);  // in this one
void bring_forward(Editor& editor, std::string_view workspace);

}  // namespace mason::editor
