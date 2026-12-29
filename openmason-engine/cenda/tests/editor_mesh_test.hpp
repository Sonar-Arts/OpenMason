// Shared by the tests of the Model workspace without its window (ctest editor_meshes): editor_mesh_*_test.cpp.
#pragma once

#include "model/mesh_document.hpp"
#include "view/camera.hpp"

#include <cmath>
#include <cstdio>

namespace mesh_test {

using namespace mason::editor;

inline int failures = 0;

#define CHECK(cond)                                                                       \
    do {                                                                                  \
        if (!(cond)) {                                                                    \
            std::fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
            ++mesh_test::failures;                                                        \
        }                                                                                 \
    } while (0)

// Ids that count, so that files can be compared.
inline NewId counted_ids() {
    return [n = 0]() mutable { return "part-" + std::to_string(++n); };
}

// A document with unit cubes, 3 apart along x, each a part "a", "b", ... Face ids: 0 .. 5, 6 .. 11, ...
std::unique_ptr<MeshDocument> cubes(int count);  // editor_mesh_test.cpp

// The vertex at a place, or -1.
inline std::int32_t vertex_at(const MeshDocument& d, const Vec3& p) {
    const auto xyz = d.derived<float>(CO_MESH_A_VERTEX_POSITIONS);
    for (std::size_t v = 0; v * 3 < xyz.size(); ++v) {
        if (std::abs(xyz[v * 3] - p[0]) + std::abs(xyz[v * 3 + 1] - p[1]) + std::abs(xyz[v * 3 + 2] - p[2]) < 1e-4f) return static_cast<std::int32_t>(v);
    }
    return -1;
}

void files();      // editor_mesh_test.cpp
void selection();  // editor_mesh_selection_test.cpp
void tools();      // editor_mesh_tools_test.cpp
void imports();    // editor_mesh_import_test.cpp
void replay();     // editor_mesh_replay_test.cpp
void faces();      // editor_mesh_faces_test.cpp

}  // namespace mesh_test
