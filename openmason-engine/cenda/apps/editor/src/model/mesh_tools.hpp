// The tools of the Model workspace, without a window: what the mouse does to a mesh. The formulas are those of the Java editor.
#pragma once

#include "model/mesh_document.hpp"
#include "view/gizmo.hpp"

namespace mason::editor {

// A tool at work. It starts when it is made, follows the mouse, and ends with confirm or cancel. The document is changed in one step.
class MeshTool {
public:
    struct Input {
        Eye eye;                    // the camera
        Mat4 placed = identity();   // where the model is
        float x = 0, y = 0;         // the mouse, in the units of the eye, y downwards
        float snap = 0;             // the grid's step; 0 = freely
        std::int32_t edge = -1;     // of the derived mesh, under the mouse
    };
    virtual ~MeshTool() = default;
    virtual const char* name() const = 0;
    virtual void move(const Input& in) = 0;     // every frame
    virtual bool confirm(const Input& in) = 0;  // a click, Enter, or its own key again. True: it is finished.
    virtual void cancel() = 0;                  // the model is as it was

    // What it would do, to draw, in the space of the model.
    std::vector<std::array<Vec3, 2>> lines;
    std::vector<Vec3> points;
    std::string says;                  // "Inset 0.125"
    std::vector<std::int32_t> chosen;  // when it is finished: the faces it worked on, as they are called now
};

// Each: null when there is nothing for it to do.
// drops: vertices let go on others become one with them.
std::unique_ptr<MeshTool> grab_tool(MeshDocument& d, std::vector<std::int32_t> vertices, bool drops, const MeshTool::Input& in);
std::unique_ptr<MeshTool> scale_tool(MeshDocument& d, std::vector<std::int32_t> vertices, const MeshTool::Input& in);
std::unique_ptr<MeshTool> inset_tool(MeshDocument& d, std::vector<std::int32_t> faces, const MeshTool::Input& in);
std::unique_ptr<MeshTool> extrude_tool(MeshDocument& d, std::vector<std::int32_t> faces, const MeshTool::Input& in);
// Cuts from edge to edge until it is cancelled; every cut is a step of its own.
std::unique_ptr<MeshTool> knife_tool(MeshDocument& d);

// ---- Edits of one moment, each one step. False when nothing came of it. What the engine refuses is thrown.
using EdgeEnds = std::array<std::int32_t, 2>;
bool split_edges(MeshDocument& d, const std::vector<EdgeEnds>& edges, float t = 0.5f);
// A vertex on an edge where the mouse is, snapped as the knife's.
bool put_vertex(MeshDocument& d, const MeshTool::Input& in);
bool join_vertices(MeshDocument& d, std::int32_t a, std::int32_t b);  // by an edge across the faces that have both
bool make_face(MeshDocument& d, const std::vector<std::int32_t>& vertices, std::int32_t material = 0);  // in this order
bool delete_faces(MeshDocument& d, const std::vector<std::int32_t>& faces);
enum class MergeAt { middle, last };
bool merge_vertices(MeshDocument& d, const std::vector<std::int32_t>& vertices, MergeAt at);

// The point of an edge under the mouse, and how far along from its first end.
struct OnEdge {
    Vec3 point{};
    float t = 0;
};
OnEdge point_on_edge(const Vec3& a, const Vec3& b, const MeshTool::Input& in);

}  // namespace mason::editor
