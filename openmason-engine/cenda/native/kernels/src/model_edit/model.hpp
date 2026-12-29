// The document: mesh, textures, parts, rig and what is derived from them, and every edit from end to end.
#pragma once

#include "mesh_ops.hpp"
#include "palette.hpp"
#include "parts.hpp"
#include "rigging.hpp"
#include "shading.hpp"
#include "textures.hpp"
#include "write_back.hpp"

#include <memory>

namespace mason::edit {

struct Release {
    void operator()(co_mesh* mesh) const { co_mesh_destroy(mesh); }
};
using Derived = std::unique_ptr<co_mesh, Release>;

struct Snapshot {
    EditMesh mesh;
    Textures textures;
    Sources sources;
    Parts::State parts;
    Shading::State shading;
    Rigging::State rigging;
    bool of_parts = false;  // the mesh is what they were baked into
};

class Model {
public:
    explicit Model(int32_t flags) : parts_only_((flags & MED_PARTS_ONLY) != 0), edits_stay_((flags & MED_EDITS_STAY) != 0) {
        parts.set_bones(&rigging.skeleton);
    }
    Model(const Model&) = delete;
    Model& operator=(const Model&) = delete;

    EditMesh mesh;
    Textures textures;
    Parts parts;
    Shading shading;
    Rigging rigging;
    Palette palette;
    std::vector<int32_t> results;
    std::vector<float> floats;

    const Sources& sources() const { return sources_; }
    const co_mesh* derived() const { return derived_.get(); }
    co_mesh* share_derived() { return co_mesh_retain(derived_.get()); }
    bool live() const { return derived_ != nullptr && !waiting_ && derived_structure_ == mesh.structure(); }

    void copy_mesh(const Model& from);
    // Fills `results` with the import's warnings.
    void import(const med_geometry& soup);
    Derived derive_with(const Textures* with, int32_t stages);

    // ---- Edits. Each reports into `change`.
    void derive(bool structural, med_change& change);
    void defer() { ++deferred_; }
    void undefer(med_change& change);

    void move(std::span<const int32_t> vertices, const float* xyz, med_change& change);
    void move_corners(const float* xyz, int32_t count, med_change& change);
    void commit(med_change& change);
    // After positions changed without the derived mesh being told.
    void follow(std::span<const int32_t> vertices, med_change& change);

    // The end of an operation that changed faces: the parts take it on, and the mesh is derived.
    Renumbering finish(const Edited& edited, med_change& change);
    // Moved vertices back into the parts they come from, where they are now. Bakes nothing.
    void take_back(std::span<const int32_t> vertices);

    int32_t merge_coincident(std::span<const int32_t> dropped, med_change* change);
    void bake(med_change& change);
    // Something moved: bakes, or notes it while a hold is open.
    void moved(med_change& change);
    // The bones are other ones: what hangs from them may have moved.
    void bones_changed(med_change& change);
    void rig_follows(med_change& change) { change.flags |= rigging.follow(parts); }
    // With `since`: only what differs between the two of the parts (Parts::restore).
    void restore(const Snapshot& s, const Snapshot* since, med_change& change);
    Snapshot capture();
    int32_t adopt_authored_uvs(float tolerance);

    // The mesh for the shading.
    Shading::View shaded() const;
    // Every edit of the shading ends with this.
    void shading_changed(med_change& change);
    // Shading::corner_normals, and which of them differ from the last call: the first corner, how many.
    const std::vector<int16_t>* corner_normals(int32_t changed[2]);

    // Baked vertices at a render corner.
    std::span<const int32_t> sources_at(int32_t corner) const;

private:
    void forget_derived() {
        if (derived_ != nullptr) shading.sync_outgoing(derived_.get());
        derived_.reset();
        imported_.reset();
    }
    // The stores follow the mesh, and its corners have other normals.
    void reshade(med_change& change);
    int32_t refresh(std::span<const int32_t> vertices, med_change& change);

    bool parts_only_, edits_stay_;
    Sources sources_;
    bool of_parts_ = false;  // the mesh is what the parts were baked into
    Derived derived_;
    int64_t derived_structure_ = -1;
    Derived imported_;  // an import's own mesh, for the derivation that follows it
    int64_t imported_structure_ = -1;
    bool dragging_ = false;  // moved since the last commit
    bool behind_ = false;    // moves the derived mesh missed
    int32_t deferred_ = 0;
    std::vector<int16_t> normals_;  // as last handed out; empty = everything flat
    bool normals_current_ = false;
    uint64_t normals_revision_ = 0;  // of the shading they are from
    bool waiting_ = false, waiting_structural_ = false;  // derivations asked for meanwhile
};

}  // namespace mason::edit
