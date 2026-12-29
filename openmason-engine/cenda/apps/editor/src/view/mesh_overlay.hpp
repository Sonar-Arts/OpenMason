// What an editor shows on a mesh: its edges, its vertices, the middle of its faces, and what of them is chosen or under the mouse.
// Lines and points have their width in pixels, lie a little in front of the mesh, and are hidden by it.
#pragma once

#include "model/mesh_document.hpp"
#include "view/camera.hpp"

namespace mason::editor {

// What is chosen among the vertices, edges and faces of a derived mesh.
enum class MeshMode { none, vertices, edges, faces };

struct MeshMarks {
    MeshMode mode = MeshMode::none;
    bool edges = true;                     // the mesh's edges also show with mode none
    std::span<const std::int32_t> chosen;  // numbers as the mode has them (faces: their ids); the last is the active one
    std::int32_t hovered = -1;
    std::uint64_t version = 0;             // another one when `chosen` is another list
    float vertex_size = 5;                 // pixels
    std::vector<std::int32_t> socketed;    // faces with a socket in their middle; they are tinted in the mode of faces
    std::vector<std::array<Vec3, 2>> lines;  // of a tool, over everything
    std::vector<Vec3> points;
};

class MeshOverlay {
public:
    MeshOverlay();  // GL; throws std::runtime_error when a shader does not build
    ~MeshOverlay();
    MeshOverlay(const MeshOverlay&) = delete;
    MeshOverlay& operator=(const MeshOverlay&) = delete;

    // Once a frame, before it is drawn, with the changes EditModel::follow got.
    void follow(const MeshDocument& document, const MeshDocument::Changes& changes);
    // Into the framebuffer that is bound, which has the mesh's depth. placed: where the model is. Leaves depth test LESS, depth writes and blending on.
    void draw(const Mat4& view, const Mat4& projection, const Mat4& placed, int width, int height, const MeshMarks& marks);

private:
    struct Gl;
    std::unique_ptr<Gl> gl_;
};

}  // namespace mason::editor
