// The parts of a model as tools tell of them and take them: rows, vertices, edges and faces by their numbers in the part.
//
// Vertex i of a part is the i-th of its geometry; its edges are those of its triangles, once each, in the order they are first used, the lower
// vertex first; its faces have the part's own ids, from 0. An agent reads them with part_mesh and gives them back in the next call.
#pragma once

#include "agent/tool.hpp"
#include "model/mesh_document.hpp"

#include <map>

namespace mason::editor::agent {

// Valid until the model changes.
struct PartMesh {
    std::int32_t place = 0;
    med_part part{};
    med_geometry geometry{};

    std::string name() const { return part.name ? part.name : ""; }
    // In the mesh of the whole model; nothing for a part without a range there.
    int vertices() const { return part.has_range ? part.vertex_count : 0; }
    int triangles() const { return part.has_range ? part.index_count / 3 : 0; }
    std::span<const float> positions() const { return {geometry.positions, static_cast<std::size_t>(geometry.vertex_count) * 3}; }
    std::span<const float> uvs() const { return {geometry.uvs, geometry.uvs ? static_cast<std::size_t>(geometry.vertex_count) * 2 : 0}; }
    std::span<const std::int32_t> indices() const { return {geometry.indices, static_cast<std::size_t>(geometry.index_count)}; }
    std::span<const std::int32_t> triangle_faces() const { return {geometry.triangle_faces, geometry.triangle_faces ? static_cast<std::size_t>(geometry.triangle_count) : 0}; }
};
PartMesh part_mesh(const med_model* m, std::size_t place);

// Where a part's vertices are in the mesh of the model. Several of them can be one there: a corner of a cube has one for each of its faces.
// Valid until the model changes.
class PartPoints {
public:
    PartPoints(med_model* m, const med_part& part);
    std::int32_t point_of(std::int32_t vertex) const;  // -1: none
    std::int32_t first_at(std::int32_t point) const;   // the first of the part's vertices there; -1: none

    struct Row {
        std::int32_t vertex = 0;
        std::size_t given = 0;  // which of the given ones it goes with
    };
    // The given ones and those at the same points, each once, ascending. What is written to one of a point has to be written to all: a file has
    // only one row for them. Where several of a point are given the last counts.
    std::vector<Row> with_same_point(std::span<const std::int32_t> vertices) const;

private:
    std::vector<std::int32_t> points_;
};

Value part_view(const PartMesh& p);  // {id, name, visible, locked, origin, position, rotation, scale, vertexCount, triangleCount}
Value part_row(const PartMesh& p);   // {name, id, verts, tris, visible}

std::vector<std::array<std::int32_t, 2>> edges_of(const PartMesh& p);
std::map<std::int32_t, std::vector<std::int32_t>> faces_of(const PartMesh& p);  // the vertices of each, as its triangles have them
// As the whole model calls them. Throw Refusal for one that is not there.
std::vector<std::int32_t> faces_in_model(const PartMesh& p, std::span<const int> faces);

// Totals, the box around everything and a row for each part: {totals, bbox, parts}.
struct ModelDigest {
    Value totals, bbox, parts;
};
ModelDigest model_digest(const MeshDocument& d);

std::string java_text(float number);       // "0.5", "1.0"
std::string stripped(std::string_view s);  // without blanks around it

}  // namespace mason::editor::agent
