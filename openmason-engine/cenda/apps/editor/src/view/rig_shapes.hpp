// Bones and sockets of a model as flat shapes: joints as diamonds, bones as spikes from head to tail, sockets as diamonds with a point to where
// they face. Those of the Java editor (BoneGizmoRenderer, AttachmentGizmoRenderer). view/rig_marks draws them.
#pragma once

#include "model/mesh_document.hpp"
#include "view/camera.hpp"

namespace mason::editor {

struct RigCorner {
    Vec3 at, color;
};
// Triangles in the space of the model; later ones lie over earlier ones. socket: the chosen one, "" = none.
std::vector<RigCorner> rig_shapes(const MeshDocument& d, std::string_view socket);

}  // namespace mason::editor
