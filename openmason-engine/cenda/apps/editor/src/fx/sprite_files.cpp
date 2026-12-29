#include "fx/sprite_files.hpp"

namespace mason::editor::fx {

fs::path sprite_file(const std::string& texture, const fs::path& folder) {
    if (texture.find('\0') != std::string::npos) return {};
    const fs::path name = from_utf8(texture);
    if (name.is_absolute()) return normalized(name);
    return folder.empty() ? fs::path() : normalized(folder / name);
}

}  // namespace mason::editor::fx
