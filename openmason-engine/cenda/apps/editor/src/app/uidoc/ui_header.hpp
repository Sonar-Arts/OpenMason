// The row above the panels: its File and Window menus, Save, Save All, Export, the file in front, and the button that takes the workspace into a window
// of its own and back. Java: UiWorkspaceHeader.
#pragma once

#include "uidoc/ui_document.hpp"

#include <imgui.h>

namespace mason::editor {

class Toolbar;
class UiWorkspace;

namespace uiwork {

class UiHeader {
public:
    explicit UiHeader(UiWorkspace& workspace) : w_(workspace) {}
    void draw();

private:
    void menu_button(Toolbar& bar, const char* label, const char* popup);  // which opens below it
    void draw_right_side(Toolbar& bar, const uidoc::UiDocument* d, bool unsaved);
    void draw_file_menu(const uidoc::UiDocument* d, bool any_unsaved);
    void draw_window_menu(const uidoc::UiDocument* d);

    UiWorkspace& w_;
    ImVec2 popup_at_{0, 0};
};

}  // namespace uiwork
}  // namespace mason::editor
