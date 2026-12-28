// Edits of the mesh back into the parts it was baked from (OpenMason #194). Without this the next bake would undo them.
#pragma once

#include "edit_mesh.hpp"
#include "parts.hpp"
#include "textures.hpp"

namespace mason::edit {

// The triangle soup vertices behind each vertex of an imported mesh.
struct Sources {
    std::vector<int32_t> offsets, vertices;  // offsets empty = not imported
    std::span<const int32_t> of(int32_t vertex) const;
    bool operator==(const Sources&) const = default;
};

// What an operation did to the faces.
struct Edited {
    struct Face {
        int32_t face;
        int32_t from;  // the face it was made of: itself when it was there before; -1 = made of vertices only
    };
    struct Vertex {
        int32_t vertex, a, b;  // new, on the way from a to b
        float t;
    };
    std::vector<Face> faces;  // changed, made or gone
    std::vector<Vertex> vertices;
};

// Where face ids went. A part that got more faces moves those of the parts after it.
class Renumbering {
public:
    int32_t operator()(int32_t face) const;
    bool empty() const { return made_.empty() && runs_.empty(); }

private:
    friend Renumbering write_back(EditMesh&, Textures&, Sources&, Parts&, const Edited&);
    struct Run {
        int32_t start, end, shift;
    };
    std::vector<Run> runs_;                         // of the parts that moved, ascending
    std::vector<std::pair<int32_t, int32_t>> made_;  // by the first
};

// Gives each edited face to the part it belongs to, in that part's space. A part's vertices keep their numbers and places,
// and new ones go behind them (Geometry::grown), so what is kept by vertex stays right. The mesh keeps its vertices. It must be
// what the parts were baked into.
Renumbering write_back(EditMesh& mesh, Textures& textures, Sources& sources, Parts& parts, const Edited& edited);

}  // namespace mason::edit
