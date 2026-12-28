// The models a new project starts with, as its template names them.
#pragma once

#include "plugin/contributions.hpp"

namespace mason::editor {

std::vector<std::string_view> shape_names();  // "cube", "pyramid" ...

// Writes <folder>/<name>.omo for each of the template's models that is not there yet. A model that cannot be made is logged
// and left out. Returns the one to show first, or an empty path.
fs::path scaffold(const ProjectTemplate& t, const fs::path& folder, const GameTargets& targets, const Contributions& known);

}  // namespace mason::editor
