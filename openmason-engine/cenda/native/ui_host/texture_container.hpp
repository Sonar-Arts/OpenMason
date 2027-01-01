// A game's own file for textures: a ZIP with a JSON manifest and an .omt in it. Everything that shows or measures textures reads the
// .omt.
#pragma once

#include "../ui_author/src/assets.hpp"  // by its place: MSVC also looks beside whoever includes this, and the editor has a plugin/assets.hpp

#include <optional>
#include <string>
#include <vector>

namespace mason::ui::host {

struct TextureContainer {
    std::string id;
    std::string extension;                  // ".sbt"
    std::string texture = "texture.omt";    // the entry
    std::string manifest = "manifest.json";
    // Fields to bring up to date when another .omt is put in, by pointer: the SHA-256 of it, and the time.
    std::string checksum = {}, written = {};
};
using Containers = std::vector<TextureContainer>;

// The .omt in it. None when it is not such a container.
std::optional<std::string> unwrap_texture(const TextureContainer& c, const std::string& file);
// The .omt in the bytes of any of them, or the bytes themselves.
std::string plain_texture(std::string bytes, const Containers& known);
std::vector<std::string> extensions_of(const Containers& known);
author::SizeOf texture_sizes(const Containers& known);  // for texture_size() and exports

}  // namespace mason::ui::host
