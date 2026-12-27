// The operations on the mesh alone. Textures and derived data are the model's business (model.hpp).
#pragma once

#include "edit_mesh.hpp"

namespace mason::edit {

struct Subdivided {
    int32_t vertex = MED_NONE;
    std::vector<int32_t> faces;
};
Subdivided subdivide_edge(EditMesh& mesh, int32_t a, int32_t b, float t);

struct Split {
    int32_t face, made;  // a .. b, b .. a
    float t;             // where across the face
    bool along_u;
};
std::vector<Split> split_faces(EditMesh& mesh, int32_t a, int32_t b);

struct Merged {
    int32_t count = 0;  // vertices merged; 0 = nothing to do
    std::vector<int32_t> rewritten, dropped;
};
Merged merge_vertices(EditMesh& mesh, int32_t keep, std::span<const int32_t> others);

// Vertices that moved.
std::vector<int32_t> scale_faces(EditMesh& mesh, std::span<const int32_t> faces, float factor, const float* pivot);

struct Ringed {
    int32_t face;
    std::vector<int32_t> quads, vertices;
};
std::vector<Ringed> inset_faces(EditMesh& mesh, std::span<const int32_t> faces, float amount);
std::vector<Ringed> extrude_faces(EditMesh& mesh, std::span<const int32_t> faces, float offset);

// The first vertex within kMatchEpsilon of a point, or MED_NONE.
int32_t vertex_near(const EditMesh& mesh, V3 p);

}  // namespace mason::edit
