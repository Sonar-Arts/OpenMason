// A game's own container for FX, as its plugin describes it (FxContainer in plugin/contributions.hpp): written from a document, and
// read back. It is a ZIP of the described manifest and every entry of the .omfx but that one's own manifest, so a game takes in
// whatever the engine can author.
#pragma once

#include "fx/names.hpp"
#include "plugin/contributions.hpp"

namespace mason::editor::fx {

// The id a game knows an FX by: itself when it has a namespace, else "<namespace>:<id>" in lower case, with '_' for anything but
// letters and digits. Throws std::invalid_argument for one that cannot be.
std::string object_id(const std::string& fx, const std::string& name_space);

// Both throw std::runtime_error, saying why. name_space: the game's.
omfx::Bytes write_container(const FxContainer& c, const omfx::Document& document, const std::string& name_space);
struct ShippedFx {
    std::string object_id;  // the FX's own id when the container has none
    omfx::Document document;
};
ShippedFx read_container(const FxContainer& c, std::span<const std::byte> file);

}  // namespace mason::editor::fx
