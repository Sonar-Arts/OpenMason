// The authoritative mesh: shared vertices, and faces as loops over them (see FACE IDS in mason/model_edit.h).
#pragma once

#include "common.hpp"

#include <algorithm>

namespace mason::edit {

class EditMesh {
public:
    struct Face {
        int32_t id;
        int32_t start;  // its loop in loops_ / uvs_
        int32_t count;  // 0 = removed
        bool authored;  // it has UVs of its own
    };

    // ---- Vertices
    int32_t vertex_count() const { return size32(positions_.size() / 3); }
    bool has_vertex(int32_t v) const { return v >= 0 && v < vertex_count(); }
    V3 position(int32_t v) const { return at(positions_.data(), v); }
    void move(int32_t v, V3 p) { put(positions_.data(), v, p); }
    int32_t add_vertex(V3 p);
    const std::vector<float>& positions() const { return positions_; }

    // ---- Faces
    int32_t face_count() const { return live_; }
    int32_t face_id_bound() const { return next_id_; }
    const Face* face(int32_t id) const;
    std::span<const int32_t> loop(const Face& f) const { return {loops_.data() + f.start, static_cast<size_t>(f.count)}; }
    // u, v per corner; empty for a face without its own.
    std::span<const float> uvs(const Face& f) const {
        if (!f.authored) return {};
        return {uvs_.data() + static_cast<size_t>(f.start) * 2, static_cast<size_t>(f.count) * 2};
    }
    std::vector<V3> outline(const Face& f) const;

    // f(face) for each, in the order they were added. It must not change the mesh.
    template <typename F>
    void each(F&& f) const {
        for (const Face& face : faces_) {
            if (face.count > 0) f(face);
        }
    }

    // Why these vertices are no polygon; empty if they are one.
    std::string objection(std::span<const int32_t> loop) const;

    // id < 0 = the next one. Refuses a taken id and a loop that is no polygon. uvs: 2 per corner, or null.
    int32_t add_face(int32_t id, std::span<const int32_t> loop, const float* uvs);
    void set_loop(int32_t id, std::span<const int32_t> loop, const float* uvs);
    bool remove_face(int32_t id);

    // Ids below this are not given to new faces.
    void reserve_ids(int32_t bound) { next_id_ = std::max(next_id_, bound); }
    // Every face gets the id to(id), all different and below `bound`; then faces are sorted by group(new id), and stay in order
    // inside a group.
    template <typename To, typename Group>
    void renumber(To&& to, Group&& group, int32_t bound) {
        compact();
        for (Face& f : faces_) f.id = to(f.id);
        std::ranges::stable_sort(faces_, {}, [&](const Face& f) { return group(f.id); });
        slots_.assign(static_cast<size_t>(bound), -1);
        for (size_t i = 0; i < faces_.size(); ++i) slots_[static_cast<size_t>(faces_[i].id)] = size32(i);
        next_id_ = bound;
        changed();
    }

    // Takes over the vertices and faces of an import.
    void take(const co_mesh* imported);

    bool same_as(const EditMesh& o) const;

    // The faces as arrays (MED_FACE_IDS .. MED_FACE_AUTHORED).
    struct Arrays {
        std::vector<int32_t> ids, offsets, authored;
        const std::vector<int32_t>* loops = nullptr;
        const std::vector<float>* uvs = nullptr;
    };
    const Arrays& arrays();

    // Changes with the faces and the number of vertices, not when vertices move.
    int64_t structure() const { return structure_; }

private:
    void changed() {
        ++structure_;
        arrays_current_ = false;
    }
    void store(Face& f, std::span<const int32_t> loop, const float* uvs);
    void compact();

    std::vector<float> positions_;
    std::vector<Face> faces_;
    std::vector<int32_t> loops_;
    std::vector<float> uvs_;       // parallel to loops_, 2 each
    std::vector<int32_t> slots_;   // face id -> faces_, -1 = none
    int32_t live_ = 0;
    int32_t next_id_ = 0;
    int64_t structure_ = 0;
    Arrays arrays_;
    bool arrays_current_ = false;
};

}  // namespace mason::edit
