// The document: mesh, textures, parts and what is derived from them, and every edit from end to end.
#pragma once

#include "mesh_ops.hpp"
#include "palette.hpp"
#include "parts.hpp"
#include "textures.hpp"

#include <memory>

namespace mason::edit {

struct Release {
    void operator()(co_mesh* mesh) const { co_mesh_destroy(mesh); }
};
using Derived = std::unique_ptr<co_mesh, Release>;

// The triangle soup vertices behind each vertex of an imported mesh. Vertices made later have none.
struct Sources {
    std::vector<int32_t> offsets, vertices;  // offsets empty = not imported
    std::span<const int32_t> of(int32_t vertex) const;
    bool operator==(const Sources&) const = default;
};

struct Snapshot {
    EditMesh mesh;
    Textures textures;
    Sources sources;
};

class Model {
public:
    explicit Model(bool parts_only) : parts_only_(parts_only) {}

    EditMesh mesh;
    Textures textures;
    Parts parts;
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

    int32_t merge_coincident(std::span<const int32_t> dropped, med_change* change);
    void bake(med_change& change);
    void restore(const Snapshot& s, med_change& change);
    Snapshot capture();
    int32_t adopt_authored_uvs(float tolerance);

    // Baked vertices at a render corner.
    std::span<const int32_t> sources_at(int32_t corner) const;

private:
    void forget_derived() {
        derived_.reset();
        imported_.reset();
    }
    int32_t refresh(std::span<const int32_t> vertices, med_change& change);

    bool parts_only_;
    Sources sources_;
    Derived derived_;
    int64_t derived_structure_ = -1;
    Derived imported_;  // an import's own mesh, for the derivation that follows it
    int64_t imported_structure_ = -1;
    bool dragging_ = false;  // moved since the last commit
    bool behind_ = false;    // moves the derived mesh missed
    int32_t deferred_ = 0;
    bool waiting_ = false, waiting_structural_ = false;  // derivations asked for meanwhile
};

}  // namespace mason::edit
