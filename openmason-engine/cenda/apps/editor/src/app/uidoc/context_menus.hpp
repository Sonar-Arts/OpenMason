// The menu of the chosen elements, the same on the canvas and in the hierarchy. Java: ContextMenus.
#pragma once

#include "app/uidoc/shared.hpp"

namespace mason::editor::uiwork {

void element_menu(Shared& s);                          // the entries, inside of an open popup
void toggle_hidden(Shared& s, const std::string& key);  // only in the designer: the document is not changed

}  // namespace mason::editor::uiwork
