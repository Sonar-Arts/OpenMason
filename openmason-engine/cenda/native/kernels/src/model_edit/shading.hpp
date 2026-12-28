// How the faces are shaded: smooth or flat, sharp edges, auto smooth, custom normals. Each part has a store of its own
// (cenda/model_shading.h), because parts shade apart; this keeps them in step with the mesh and makes its corner normals.
//
// Stores go by the part's own face ids and by position, so they outlive a new triangulation. After every change of the mesh
// `sync` tells them what happened: vertices moved, or the faces are others.
#pragma once

#include "common.hpp"
#include "cenda/model_shading.h"

#include <map>
#include <memory>
#include <optional>
#include <string>

namespace mason::edit {

class Shading {
public:
    // A part's face ids in the mesh.
    struct Span {
        std::string part;
        int32_t face_start, face_count;
    };
    // The mesh as it is: derived (null = none), and the parts it comes from.
    struct View {
        const co_mesh* mesh = nullptr;
        std::vector<Span> spans;
    };
    // Which stores: part ids, and kUnowned for faces that belong to no part.
    using Keys = std::vector<std::string>;
    static constexpr const char* kUnowned = "";
    // A corner of a flat face: it is lit with the face's own normal (ModelNormalGlsl.FLAT). The encoder never writes it.
    static constexpr int16_t kFlat = INT16_MIN;

    Shading() = default;
    Shading(const Shading&) = delete;
    Shading& operator=(const Shading&) = delete;

    bool empty() const { return stores_.empty(); }  // everything is flat
    // Some store holds something.
    bool any() const;

    // ---- In step with the mesh
    // The stores follow `now`.
    void sync(const View& now);
    // The same for the mesh that is about to go, under the spans of the last sync.
    void sync_outgoing(const co_mesh* mesh);
    // The stores already fit this mesh (after restore and load).
    void adopt(const View& now);
    void clear();

    // ---- Edits. Faces are the mesh's ids. keys null = every one that has faces.
    void set_smooth(const View& now, std::span<const int32_t> faces, bool smooth);
    // The faces (null = all of the keys) become smooth, and their parts get the angle; <= 0 = off.
    void set_auto_smooth(const View& now, const Keys* keys, const std::vector<int32_t>* faces, float degrees);
    // edges: 6 floats each, both ends as they are in the mesh.
    void mark_sharp(const View& now, const Keys* keys, std::span<const float> edges, bool sharp);
    void clear_sharp(const Keys* keys);  // null = every store
    void clear_custom_normals(const View& now, const Keys* keys, const std::vector<int32_t>* faces);  // faces null = all of the stores
    // The faces of the keys (null = all), ascending.
    static std::vector<int32_t> faces_of(const View& now, const Keys* keys);

    // ---- What there is
    // Octahedral snorm16 pairs, one per render corner, kFlat for flat ones. Null when nothing is smooth. Valid until the next call.
    const std::vector<int16_t>* corner_normals(const View& now);
    struct Summary {
        std::string key;
        int32_t faces = 0, smooth = 0, sharp_edges = 0, custom_normals = 0;
        float auto_smooth = 0;
    };
    std::vector<Summary> summary(const View& now);
    // Another number after a change of any store, also one made on the store itself.
    uint64_t revision() const {
        uint64_t sum = stores_.size();
        for (const auto& [key, store] : stores_) sum += co_shading_revision(store.get());
        return sum;
    }
    // Null when there is none.
    const co_shading* store(const std::string& key) const;

    // ---- Undo
    using Kept = std::shared_ptr<const co_shading>;
    struct State {
        std::vector<std::pair<std::string, Kept>> stores;
        // A store that holds nothing is as good as none.
        bool same_as(const State& o) const;
    };
    State capture(const View& now);
    void restore(const State& s, const View& now);

    // ---- Files (.omo 1.9)
    // From a document with its mesh, its parts and its shading. A document without parts: all of it is `fallback`'s. The parts must be
    // in the model already.
    void load(const co_doc* doc, const std::string& fallback, const View& now);
    // Into a document that already has the mesh and the parts that are written.
    void save(co_doc* doc, const View& now);

private:
    struct Destroy {
        void operator()(co_shading* s) const { co_shading_destroy(s); }
    };
    using Store = std::unique_ptr<co_shading, Destroy>;

    // A store's part of the render mesh, with its own corner numbers and face ids.
    struct Slice {
        std::string key;
        std::vector<int32_t> corners;       // the mesh's
        std::vector<int32_t> corner_faces;  // per corner
        std::vector<float> positions;
        std::vector<int32_t> indices, triangle_faces;
    };
    static std::vector<Slice> slice(const View& v);

    // What a store last saw of its part.
    struct Baseline {
        std::vector<int32_t> corner_faces;
        std::vector<float> positions;
    };
    struct Normals {
        const co_shading* store = nullptr;
        uint64_t revision = 0;
        std::vector<float> positions;
        std::vector<int32_t> indices, triangle_faces;
        std::vector<int16_t> oct;
    };

    // The store of a key, made (all flat) when there is none.
    co_shading* open(const std::string& key, const View& now);
    co_shading* find(const std::string& key);
    static std::vector<std::pair<std::string, std::vector<int32_t>>> own_faces(const View& now, std::span<const int32_t> faces);

    std::vector<std::pair<std::string, Store>> stores_;  // in the order they were made: files are written in it
    std::map<std::string, Baseline> baselines_;
    std::map<std::string, Normals> normals_;
    std::vector<Span> last_spans_;
    std::vector<int16_t> corners_;
};

}  // namespace mason::edit
