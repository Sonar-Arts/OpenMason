// The parts of a model: what they are, how they hang together, and baking them into one mesh.
#pragma once

#include "common.hpp"
#include "matrix.hpp"
#include "shared.hpp"
#include "textures.hpp"

#include <optional>
#include <string>
#include <unordered_map>

namespace mason::edit {

struct Geometry {
    std::vector<float> positions, uvs;
    std::vector<int32_t> indices, triangle_faces;
    bool has_uvs = false, has_faces = false;
    int32_t face_count = 0;
    // The last of its vertices, which edits of the mesh added: each lies on the way from a to b, two before it.
    struct Grown {
        int32_t a, b;
        float t;
        bool operator==(const Grown&) const = default;
    };
    std::vector<Grown> grown;

    bool operator==(const Geometry& o) const;
    int32_t vertex_count() const { return size32(positions.size() / 3); }
    // Copies and checks. `part` names it in the complaint.
    static Geometry of(const med_geometry& g, const std::string& part);
    med_geometry view() const;
};

struct Range {
    int32_t vertex_start = 0, vertex_count = 0, index_start = 0, index_count = 0, face_start = 0, face_count = 0;
    bool has_vertex(int32_t v) const { return v >= vertex_start && v < vertex_start + vertex_count; }
};

struct Placement {
    V3 origin{0, 0, 0}, position{0, 0, 0}, rotation{0, 0, 0}, scale{1, 1, 1};
    static Placement of(const float* v);  // 12 floats, in this order
    bool operator==(const Placement& o) const;
    Matrix matrix() const;
};

struct Part {
    std::string id;
    std::optional<std::string> name, parent, bone;
    Placement placement;
    bool visible = true, locked = false;
    std::optional<Range> range;
    Shared<Geometry> geometry;
    int64_t revision = 0;  // of the geometry
    std::optional<Matrix> baked, unbaked;  // what its vertices were moved by, and back

    // World matrix, worked out on demand.
    std::optional<Matrix> world;
    bool working_out = false;

    // The same to somebody who edits it, whatever its revision.
    bool same_as(const Part& o) const;
};

class Parts;

// Where parents are that are no parts: the bones.
class ParentFrames {
public:
    virtual ~ParentFrames() = default;
    virtual std::optional<Matrix> parent_frame(const std::string& id, Parts& parts) = 0;  // none: it has no such parent
};

class Parts {
public:
    const std::vector<Part>& all() const { return parts_; }
    int32_t count() const { return size32(parts_.size()); }
    const Part& at(int32_t part) const;
    int32_t find(const std::string& id) const;  // -1: none

    void set_bones(ParentFrames* bones) { bones_ = bones; }  // asked before the host

    void set_parents(med_parent_fn parents, void* user) {
        parents_ = parents;
        user_ = user;
        forget_worlds();
    }
    const Matrix& world(int32_t part);
    void forget_worlds() {
        for (Part& p : parts_) p.world.reset();
    }

    // ---- Changes. Whoever calls them bakes afterwards.
    int32_t add(const med_part& part, Geometry geometry);
    int32_t duplicate(int32_t part, const std::string& id);
    int32_t merge(std::span<const int32_t> parts, const std::string& id, const std::string& name);
    void replace(std::span<const med_part> parts, std::span<const med_geometry> geometry);
    void remove(int32_t part);

    void rename(int32_t part, const char* name) { mine(part).name = name != nullptr ? std::optional<std::string>(name) : std::nullopt; }
    void lock(int32_t part, bool locked) { mine(part).locked = locked; }
    bool show(int32_t part, bool visible);
    bool attach(int32_t part, const char* parent);
    bool place(int32_t part, const Placement& placement);
    bool set_geometry(int32_t part, Geometry geometry);  // false when it is locked
    bool set_positions(int32_t part, std::vector<float> positions);  // the same
    int32_t move_vertex(int32_t part, int32_t vertex, V3 to);

    struct Moved {
        std::span<const int32_t> vertices;  // of the baked mesh: one place, maybe in several parts
        V3 to;
    };
    // Moved places of the baked mesh back into the parts: in each part that has one, everything at its old place there
    // moves. The last one wins.
    void take(std::span<const Moved> moved);

    // ---- Undo
    struct State {
        std::vector<Part> parts;
        std::vector<Range> removed;
        int32_t named = 0;
        bool same_as(const State& o) const;
    };
    State capture() const { return {parts_, removed_, named_}; }
    // Back to `to`. With `since`, the state somebody went to from there, only what differs between the two: what else was done to
    // the parts afterwards stays. True when they are not as they were baked then.
    bool restore(const State& to, const State* since);

    // For write_back.
    struct Growth {
        int32_t part;
        Geometry geometry;
    };
    // Takes these on, and gives every part its new range.
    void grow(std::vector<Growth> parts);

    // ---- Baking
    struct Bake {
        Geometry mesh;
        std::vector<Textures::Renumbered> faces;  // model-wide ids that changed
    };
    const Bake& bake();
    const Bake& last_bake() const { return bake_; }
    bool moved_since_bake();
    int64_t bakes() const { return bakes_; }

    int32_t holds = 0;
    bool pending = false;

private:
    Part& mine(int32_t part) { return const_cast<Part&>(at(part)); }
    void index();
    void lay_out();
    void combine(std::span<const int32_t> parts, bool own_placement, Geometry& out);

    std::vector<Part> parts_;
    std::unordered_map<std::string, int32_t> by_id_;
    ParentFrames* bones_ = nullptr;
    med_parent_fn parents_ = nullptr;
    void* user_ = nullptr;
    int32_t named_ = 0;
    int64_t revisions_ = 0;
    int64_t bakes_ = 0;
    std::vector<Range> removed_;  // since the last bake
    Bake bake_;
};

}  // namespace mason::edit
