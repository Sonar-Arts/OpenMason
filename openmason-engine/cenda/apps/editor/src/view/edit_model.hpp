// A model that is edited, on the GPU. After an edit only what changed is sent again: a drag costs what it moves.
#pragma once

#include "model/mesh_rig.hpp"
#include "paint/pixels.hpp"
#include "view/pick.hpp"

#include "mason/model_draw.h"

namespace mason::editor {

class EditModel {
public:
    EditModel();  // GL; throws std::runtime_error
    ~EditModel();
    EditModel(const EditModel&) = delete;
    EditModel& operator=(const EditModel&) = delete;

    // Once a frame, before it is drawn: what Document::take_changes gave.
    void follow(const MeshDocument& document, const MeshDocument::Changes& changes);

    // The same: how the shape keys stand, and which vertex groups do not show. Edges and vertices are still picked where the overlay draws them, on
    // the mesh as it is without that.
    void show(const MeshDocument& document, const ShapePreview& preview);

    // This on a material until the next follow() that brings pictures: somebody is painting it.
    void show_picture(std::int32_t material, const paint::Pixels& picture);

    bool empty() const { return !plan_; }
    // A part is shown elsewhere than its vertices are: it is being moved.
    bool parts_moved() const { return moved_; }

    // What can be picked: faces by their id, edges and vertices by their numbers in the derived mesh.
    Pickable pickable(const Mat4& placed) const;
    // Borrows from `p`, which pickable() made.
    mmd_draw draw(const Pickable& p) const;
    const std::vector<mmd_material>& materials() const { return materials_; }

private:
    void send_corners(const MeshDocument& d, const MeshDocument::Changes& changes, bool structure);
    void send_triangles(const MeshDocument& d);
    void send_normals(const MeshDocument& d);
    void send_pictures(const MeshDocument& d);
    void bind_parts(const MeshDocument& d);
    void send_keys(const MeshDocument& d);
    void clear_pictures();

    Handle<cr_morphs, cr_morphs_destroy> keys_;          // before the mesh, which uses them
    Handle<co_mask_plan, co_mask_plan_destroy> groups_;  // and before the plan
    Handle<mmd_mesh, mmd_mesh_destroy> mesh_;
    Handle<mmd_plan, mmd_plan_destroy> plan_;
    std::vector<float> values_;  // of the keys
    std::int32_t mask_ = 0;      // of the plan: without the hidden groups
    std::unique_ptr<GpuPickTable> table_;
    std::vector<mmd_material> materials_;
    std::vector<float> joints_;
    std::int32_t slots_ = 0;
    std::uint64_t version_ = 0;
    bool moved_ = false;
};

}  // namespace mason::editor
