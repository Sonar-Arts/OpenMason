// What the editor asks of the desktop it runs on.
#pragma once

#include "core/files.hpp"

namespace mason::editor {

// Shows a folder in the file manager. Does not wait for it. False when there is nothing to start it with, or no such folder.
bool show_folder(const fs::path& folder);

}  // namespace mason::editor
