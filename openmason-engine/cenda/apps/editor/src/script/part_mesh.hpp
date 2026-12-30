// The mesh of one part, taken out of its model to be edited and put back. So a part keeps its own geometry whatever moves it later.
#pragma once

#include "model/handle.hpp"
#include "script/command.hpp"

#include "mason/model_edit.h"

#include <map>

namespace mason::editor::script {

struct PartGeometry {
    std::vector<float> positions, uvs;
    std::vector<std::int32_t> indices, faces;  // faces: one a triangle
    bool has_uvs = false, has_faces = false;
    int face_count = 0;

    int vertex_count() const { return static_cast<int>(positions.size() / 3); }
    int triangle_count() const { return static_cast<int>(indices.size() / 3); }
    Vec3 vertex(int i) const;
    int face_of(int triangle) const { return has_faces ? faces[static_cast<std::size_t>(triangle)] : triangle; }
    void count_faces();  // from the triangles
    med_geometry view() const;
    static PartGeometry of(const med_model* model, int part);
};

class PartMesh {
public:
    // Its faces have the numbers of the part's.
    explicit PartMesh(const PartGeometry& from);
    med_model* model() const { return model_.get(); }
    int vertex_of(int in_part) const;  // -1: none
    int vertices_in_part() const { return static_cast<int>(vertex_of_.size()); }

    struct Flat {
        PartGeometry geometry;
        std::map<int, int> now;  // what the faces are called there, without gaps
    };
    Flat flatten() const;

private:
    Handle<med_model, med_destroy> model_;
    std::vector<int> vertex_of_;
};

// The faces of a part that look along "+y", "north", ... in the world, by 30 degrees at most.
inline constexpr int kFacingDegrees = 30;
Ints faces_towards(med_model* model, int part, const std::string& name, const Text& direction);

// {totals, bbox, parts}: the whole model in a few numbers.
Value summary(med_model* model);

[[noreturn]] void refuse();  // with the engine's reason

}  // namespace mason::editor::script
