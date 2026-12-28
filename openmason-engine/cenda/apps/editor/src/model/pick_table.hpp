// The numbers picking answers with: which face, edges and vertex each triangle of a drawn mesh belongs to. A workspace that
// edits a mesh fills one with its own numbers; for a model that is only shown there is pick_table.
#pragma once

#include "model/model_asset.hpp"

namespace mason::editor {

struct PickTable {
    struct Triangle {
        std::int32_t face = -1;
        std::array<std::int32_t, 3> edges{-1, -1, -1};  // of the sides 0-1, 1-2, 2-0; -1 = a cut through the face
    };
    std::vector<Triangle> triangles;     // in the order of the index buffer
    std::vector<std::int32_t> vertices;  // for each vertex of the buffer: the one it is, once corners in one place are one
};

// face = the index in ModelAsset::faces, which names the part and the material. Vertices are one where a part has several in
// the same place.
PickTable pick_table(const ModelAsset& model);

}  // namespace mason::editor
