// What is chosen on a mesh: vertices, edges or faces, in the order they were chosen. The last is the active one.
#pragma once

#include "model/mesh_document.hpp"
#include "view/gizmo.hpp"
#include "view/mesh_overlay.hpp"

namespace mason::editor {

class MeshSelection {
public:
    MeshMode mode() const { return mode_; }
    void set_mode(MeshMode mode);  // another one: nothing is chosen
    // Numbers in the derived mesh; faces by their id.
    const std::vector<std::int32_t>& chosen() const { return chosen_; }
    bool has(std::int32_t id) const;
    bool empty() const { return chosen_.empty(); }
    std::uint64_t version() const { return version_; }  // another one when `chosen` is

    void toggle(const MeshDocument& d, std::int32_t id);
    void choose(const MeshDocument& d, std::vector<std::int32_t> ids, bool more = false);  // more: beside what is chosen already
    void clear();
    void choose_all(const MeshDocument& d);
    // From the edge under the mouse on, as far as the quads go. Faces need the face, too. ring: across the edges instead of along them; for faces
    // both are the same.
    void choose_loop(const MeshDocument& d, std::int32_t edge, std::int32_t face, bool ring, bool more);
    // Vertices in the rectangle; edges with both ends in it; faces with their middle in it. Also those behind others. Corners in the units of the eye.
    void choose_box(const MeshDocument& d, const Eye& eye, const Mat4& placed, std::array<float, 2> from, std::array<float, 2> to, bool more);

    // Once a frame: after an edit, what is gone is no longer chosen, and edges and faces may be called otherwise: a part that got more faces moves the ids of
    // those behind it. When vertices have other numbers, only faces stay chosen.
    void follow(const MeshDocument& d);

    // The vertices of all that is chosen, ascending, once each.
    std::vector<std::int32_t> vertices(const MeshDocument& d) const;
    // The chosen edges by their ends.
    const std::vector<std::array<std::int32_t, 2>>& edge_ends() const { return ends_; }

private:
    void changed() { ++version_; }
    void remember(const MeshDocument& d);  // what `chosen_` is, however it is numbered

    MeshMode mode_ = MeshMode::none;
    std::vector<std::int32_t> chosen_;
    std::vector<std::array<std::int32_t, 2>> ends_;  // of the chosen edges: their numbers change with every edit, their ends do not
    std::vector<std::pair<std::string, std::int32_t>> homes_;  // of the chosen faces: the part, and which of its faces
    std::uint64_t version_ = 1;
    std::int64_t revision_ = -1, numbering_ = -1;
};

}  // namespace mason::editor
