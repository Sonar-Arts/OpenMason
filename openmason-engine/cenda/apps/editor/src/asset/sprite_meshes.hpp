// A sprite as something solid: every visible pixel a box, made by the engine's mesher (cenda/sprite_mesh.h) into an .omo whose one material is the
// picture. Items that are only a texture are drawn in a world by it. The Java plugin's ItemMeshConverter and the engine's SpriteMeshOmo.
#pragma once

#include "asset/asset_state.hpp"

namespace mason::editor::asset {

// The .omo of an .omt, its layers over each other with their opacity. Null when nothing in it can be seen. Throws std::runtime_error.
Blob sprite_mesh(const std::string& omt, const std::string& name);
// Whether they are the same mesh with the same pixels; how small they are packed does not count.
bool same_mesh(const std::string& a, const std::string& b);

// Gives a container of a texture its meshes. again: also where there is one. Returns how many are other ones now.
// note: gets a line for the user when one could not be made (it keeps what it had) or shows nothing (it has none).
int make_meshes(const AssetContainer& c, AssetState& s, bool again, std::string* note = nullptr);

}  // namespace mason::editor::asset
