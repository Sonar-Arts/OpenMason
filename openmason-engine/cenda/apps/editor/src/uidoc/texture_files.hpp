// The files behind the textures a UI document shows. A game may ship textures in a container of its own: a ZIP that holds the .omt
// they are made of. Such a container is edited through "<name>.omt" beside it, the source of its layers, and is written anew with
// what it says about itself whenever that file is saved.
#pragma once

#include "assets.hpp"
#include "core/files.hpp"
#include "plugin/contributions.hpp"

#include <map>
#include <span>

namespace mason::editor::uidoc {

using Containers = std::vector<TextureContainer>;

const TextureContainer* container_of(std::string_view file_name, const Containers& known);  // by its extension; null: none
// The .omt in it. None when it is not such a container.
std::optional<std::string> unwrap_texture(const TextureContainer& c, const std::string& file);
// The container with another .omt in it. None when it cannot be written.
std::optional<std::string> rewrap_texture(const TextureContainer& c, const std::string& file, const std::string& omt);
// The .omt in the bytes of any of them, or the bytes themselves.
std::string plain_texture(std::string bytes, const Containers& known);

std::vector<std::string> extensions_of(const Containers& known);
mason::ui::author::SizeOf texture_sizes(const Containers& known);  // for texture_size() and exports

// The source of a container's layers, written from the container when there is none. One that is older than the container and differs
// from it is written anew, and what it was is kept as "<name>.omt.stale". Throws std::runtime_error.
fs::path omt_source_for(const fs::path& container, const Containers& known);
fs::path omt_sibling_of(const fs::path& container, const Containers& known);
std::optional<fs::path> container_sibling_of(const fs::path& omt, const Containers& known);
void rewrap_container(const fs::path& container, const fs::path& omt, const Containers& known);  // throws std::runtime_error

struct EditableTexture;  // images.hpp

// "Edit texture": which file the Texture Editor opens, and what a save there changes.
class TextureLinks {
public:
    // Opens an .omt; answers why it did not, "" when it did.
    using Open = std::function<std::string(const fs::path& omt)>;
    std::string edit(const EditableTexture& t, const Open& open, const Containers& known);  // a message, "" when it is open

    // The file was saved: writes the container it is the source of. All files that changed. Throws std::runtime_error.
    std::vector<fs::path> saved(const fs::path& file, const Containers& known) const;
    std::optional<fs::path> container_for(const fs::path& omt, const Containers& known) const;  // opened from here, else the one beside it

private:
    std::map<fs::path, fs::path> opened_;  // container by its .omt
};

}  // namespace mason::editor::uidoc
