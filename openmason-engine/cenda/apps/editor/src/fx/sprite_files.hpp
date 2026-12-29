// Pictures that effects name but the document does not have: files, beside it or by their whole path.
#pragma once

#include "core/files.hpp"

namespace mason::editor::fx {

// Where that is, whether or not it is there. Empty for a relative name without a folder.
fs::path sprite_file(const std::string& texture, const fs::path& folder);

}  // namespace mason::editor::fx
