// Asset containers in the editor: what a plugin describes (AssetContainer in plugin/contributions.hpp), read into an AssetState and written
// from one. Reading and writing are the engine's (omformat/container.hpp), as is all this shares with a running game.
#pragma once

#include "asset/asset_state.hpp"

#include <span>

namespace mason::editor::asset {

// Throws std::runtime_error; what had to be left out is in the log. `forms` stay empty: whoever has the scripts fills them.
AssetState read_container(const AssetContainer& c, std::span<const std::byte> file, const std::string& name);
// Throws std::runtime_error. The forms are written into the manifest before (AssetDocument).
std::string write_container(const AssetContainer& c, const AssetState& s);
// The FX bindings of a manifest that can be read; the log has the others.
std::vector<FxBinding> known_fx_bindings(const Value& list);

// The ids of a model's parts and bones; empty when it cannot be read.
std::vector<std::string> part_ids(const std::string& omo);
// The parts a clip moves that a model does not have, "a, b"; "" = it fits.
std::string missing_parts(const std::vector<std::string>& wanted, const std::vector<std::string>& there);

// What stands where the target's folders are told apart (AssetContainer::folder_by).
std::string folder_part(const AssetContainer& c, const AssetState& s);

std::string human_bytes(std::size_t n);  // "512 B", "12.3 KB", "4.0 MB"

}  // namespace mason::editor::asset
