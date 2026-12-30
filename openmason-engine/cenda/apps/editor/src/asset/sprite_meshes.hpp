// A sprite as something solid: every visible pixel a box, made by the engine's mesher (cenda/sprite_mesh.h) into an .omo whose one material is the
// picture. Items that are only a texture are drawn in a world by it. The Java plugin's ItemMeshConverter and the engine's SpriteMeshOmo.
#pragma once

#include "asset/asset_state.hpp"

#include "omformat/image.hpp"

#include <array>

namespace mason::editor::asset {

// How a sprite is laid out. As it is, the frame items are held and dropped in: small cells, and the whole lifted by 0.3.
struct SpriteLayout {
    float cell = 0.02f, depth = 0.02f;
    int visible = 10;  // the least alpha
    bool merged = true;  // false: a quad for each side of a pixel
};
struct SpriteMesh {
    int opaque = 0, quads = 0, triangles = 0, vertices = 0;
    std::array<int, 6> sides{};  // quads: front, back, right, left, top, bottom
    std::array<float, 3> low{}, high{};
    std::string omo;  // empty when nothing can be seen
};
// The visible layers of an .omt over each other with their opacity. Throws std::runtime_error.
cenda::omformat::RgbaImage sprite_picture(const std::string& omt);
// Throws std::runtime_error with the mesher's reason.
SpriteMesh sprite_mesh(const cenda::omformat::RgbaImage& picture, const std::string& name, const SpriteLayout& layout);

// The .omo of an .omt, its layers over each other with their opacity. Null when nothing in it can be seen. Throws std::runtime_error.
Blob sprite_mesh(const std::string& omt, const std::string& name);
// Whether they are the same mesh with the same pixels; how small they are packed does not count.
bool same_mesh(const std::string& a, const std::string& b);

// Gives a container of a texture its meshes. again: also where there is one. Returns how many are other ones now.
// note: gets a line for the user when one could not be made (it keeps what it had) or shows nothing (it has none).
int make_meshes(const AssetContainer& c, AssetState& s, bool again, std::string* note = nullptr);

}  // namespace mason::editor::asset
