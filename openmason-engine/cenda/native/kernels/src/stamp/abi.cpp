// The stamp sets (mason/stamp.h): numbers, names, worlds.

#include "stamp.hpp"

#include "../voxel_world/mesh_internal.hpp"

#include <algorithm>
#include <cstring>
#include <new>

namespace mason::stamp {

static_assert(sizeof(mbs_mesh) == 40 && sizeof(mbs_layers) == 64 && sizeof(mbs_vertex) == 36 && sizeof(mbs_look) == 16
              && sizeof(mbs_binding) == 40 && sizeof(mbs_step) == 20);

namespace {
thread_local std::string t_error;
}

int32_t fail(int32_t code, const std::string& why) {
    t_error = why;
    return code;
}

const char* problem(const mbs_mesh* mesh) {
    if (mesh == nullptr || mesh->positions == nullptr || mesh->indices == nullptr || mesh->vertex_count <= 0
        || mesh->index_count <= 0 || mesh->index_count % 3 != 0) {
        return "a mesh without triangles";
    }
    const bool inside = std::all_of(mesh->indices, mesh->indices + mesh->index_count,
                                    [&](int32_t i) { return i >= 0 && i < mesh->vertex_count; });
    return inside ? nullptr : "a triangle has a vertex the mesh has not";
}

const char* problem(const mbs_layers* layers) {
    if (layers == nullptr) return "no layers";
    if (layers->tiles == nullptr && layers->authored_count > 0
        && (layers->authored == nullptr || layers->authored_layers == nullptr)) {
        return "authored faces without ids or layers";
    }
    return nullptr;
}

namespace {

const Stamp* stamp_of(const mbs_set* set, int32_t stamp) {
    if (set == nullptr || stamp < 0 || static_cast<size_t>(stamp) >= set->stamps.size()) {
        fail(MBS_ERR_ARG, "no such stamp");
        return nullptr;
    }
    return set->stamps[static_cast<size_t>(stamp)].get();
}

int32_t add(mbs_set& set, Stamp&& stamp) {
    set.stamps.push_back(std::make_unique<const Stamp>(std::move(stamp)));
    return static_cast<int32_t>(set.stamps.size() - 1);
}

// Copies as many as fit, returns how many there are.
template <typename T>
int32_t hand_out(const std::vector<T>& from, T* out, int32_t cap) {
    if (out != nullptr && cap > 0) std::copy_n(from.begin(), std::min(from.size(), static_cast<size_t>(cap)), out);
    return static_cast<int32_t>(from.size());
}

}  // namespace

}  // namespace mason::stamp

using namespace mason::stamp;

extern "C" {

int32_t mbs_abi_version(void) { return MBS_ABI_VERSION; }
const char* mbs_last_error(void) { return t_error.c_str(); }

int32_t mbs_cube_face(int32_t side) {
    constexpr int32_t kFaces[kSides] = {4, 5, 0, 1, 3, 2};
    return side >= 0 && side < kSides ? kFaces[side] : fail(MBS_ERR_ARG, "no such side");
}

mbs_set* mbs_create(void) {
    auto* set = new (std::nothrow) mbs_set;
    if (set == nullptr) fail(MBS_ERR_MEMORY, "out of memory");
    return set;
}

void mbs_destroy(mbs_set* set) { delete set; }

// ---- stamps

int32_t mbs_bake(mbs_set* set, const mbs_mesh* mesh, const mbs_layers* layers) {
    if (set == nullptr) return fail(MBS_ERR_ARG, "null set");
    if (const char* why = problem(mesh); why != nullptr) return fail(MBS_ERR_ARG, why);
    if (const char* why = problem(layers); why != nullptr) return fail(MBS_ERR_ARG, why);
    return guarded([&] { return add(*set, bake(*mesh, *layers)); });
}

int32_t mbs_empty(mbs_set* set) {
    if (set == nullptr) return fail(MBS_ERR_ARG, "null set");
    return guarded([&] { return add(*set, Stamp{}); });
}

int32_t mbs_turn(mbs_set* set, int32_t stamp, int32_t quarter_turns) {
    const Stamp* from = stamp_of(set, stamp);
    if (from == nullptr) return MBS_ERR_ARG;
    const int32_t turns = ((quarter_turns % 4) + 4) % 4;
    return turns == 0 ? stamp : guarded([&] { return add(*set, turned(*from, turns)); });
}

int32_t mbs_flip(mbs_set* set, int32_t stamp) {
    const Stamp* from = stamp_of(set, stamp);
    return from == nullptr ? MBS_ERR_ARG : guarded([&] { return add(*set, flipped(*from)); });
}

int32_t mbs_other_half(mbs_set* set, int32_t stamp, int32_t side) {
    const Stamp* from = stamp_of(set, stamp);
    if (from == nullptr) return MBS_ERR_ARG;
    if (side < 0 || side >= kSides) return fail(MBS_ERR_ARG, "no such side");
    return guarded([&] { return add(*set, other_half(*from, side)); });
}

int32_t mbs_join(mbs_set* set, int32_t half, int32_t other) {
    const Stamp *a = stamp_of(set, half), *b = stamp_of(set, other);
    return a == nullptr || b == nullptr ? MBS_ERR_ARG : guarded([&] { return add(*set, joined(*a, *b)); });
}

int32_t mbs_same(const mbs_set* set, int32_t a, int32_t b) {
    const Stamp *x = stamp_of(set, a), *y = stamp_of(set, b);
    return x == nullptr || y == nullptr ? MBS_ERR_ARG : x == y || same(*x, *y) ? 1 : 0;
}

int32_t mbs_occludes(const mbs_set* set, int32_t stamp) {
    const Stamp* of = stamp_of(set, stamp);
    return of == nullptr ? MBS_ERR_ARG : static_cast<int32_t>(of->occludes);
}

int32_t mbs_cube(const mbs_set* set, int32_t stamp) {
    const Stamp* of = stamp_of(set, stamp);
    return of == nullptr ? MBS_ERR_ARG : cube(*of, nullptr);
}

int32_t mbs_vertices(const mbs_set* set, int32_t stamp, int32_t counts[MBS_BUCKETS], mbs_vertex* out, int32_t cap) {
    const Stamp* of = stamp_of(set, stamp);
    if (of == nullptr) return MBS_ERR_ARG;
    for (int32_t b = 0; counts != nullptr && b < MBS_BUCKETS; b++) counts[b] = static_cast<int32_t>(of->count(b));
    return hand_out(of->vertices, out, cap);
}

// ---- names

int32_t mbs_put(mbs_set* set, int32_t block, const char* state, int32_t stamp) {
    if (stamp_of(set, stamp) == nullptr) return MBS_ERR_ARG;
    if (block < 0 || block > 65535) return fail(MBS_ERR_ARG, "block out of range");
    return guarded([&] {
        mbs_set::Block& of = set->blocks[block];
        if (state == nullptr) {
            of.own = stamp;
            return static_cast<int32_t>(MBS_OK);
        }
        int32_t& named = set->by_state[state].try_emplace(block, MBS_NONE).first->second;
        if (named == MBS_NONE) {
            of.states.emplace_back(state, stamp);
        } else {
            std::find_if(of.states.begin(), of.states.end(), [&](const auto& s) { return s.first == state; })->second = stamp;
        }
        named = stamp;
        return static_cast<int32_t>(MBS_OK);
    });
}

int32_t mbs_find(const mbs_set* set, int32_t block, const char* state) {
    if (set == nullptr) return fail(MBS_ERR_ARG, "null set");
    if (state == nullptr) {
        const auto at = set->blocks.find(block);
        return at == set->blocks.end() ? MBS_NONE : at->second.own;
    }
    const auto named = set->by_state.find(state);
    if (named == set->by_state.end()) return MBS_NONE;
    const auto at = named->second.find(block);
    return at == named->second.end() ? MBS_NONE : at->second;
}

int32_t mbs_states(const mbs_set* set, int32_t block, char* out, int32_t cap) {
    if (set == nullptr) return fail(MBS_ERR_ARG, "null set");
    const auto at = set->blocks.find(block);
    if (at == set->blocks.end()) return 0;
    size_t bytes = 0;
    for (const auto& [name, stamp] : at->second.states) bytes += name.size() + 1;
    if (out != nullptr && static_cast<int64_t>(bytes) <= cap) {
        for (const auto& [name, stamp] : at->second.states) {
            std::memcpy(out, name.c_str(), name.size() + 1);
            out += name.size() + 1;
        }
    }
    return static_cast<int32_t>(bytes);
}

int32_t mbs_with_state(const mbs_set* set, const char* state, int32_t* blocks, int32_t* stamps, int32_t cap) {
    if (set == nullptr || state == nullptr) return fail(MBS_ERR_ARG, "null set or state");
    const auto named = set->by_state.find(state);
    if (named == set->by_state.end()) return 0;
    int32_t count = 0;
    for (const auto& [block, stamp] : named->second) {
        if (stamp == mbs_find(set, block, nullptr)) continue;
        if (count < cap && blocks != nullptr && stamps != nullptr) {
            blocks[count] = block;
            stamps[count] = stamp;
        }
        count++;
    }
    return count;
}

// ---- in a world

int32_t mbs_quads(const mbs_set* set, int32_t stamp, const mbs_look* look, cv_model_quad* out, int32_t cap,
                  int32_t* clipped) {
    const Stamp* of = stamp_of(set, stamp);
    if (of == nullptr || look == nullptr) return fail(MBS_ERR_ARG, "no such stamp, or no look");
    return guarded([&] {
        bool cut = false;
        const std::vector<cv_model_quad> made = quads(*of, *look, &cut);
        if (clipped != nullptr) *clipped = cut ? 1 : 0;
        return hand_out(made, out, cap);
    });
}

int32_t mbs_bind(const mbs_set* set, cv_world* world, mbs_binding* bindings, int32_t count) {
    namespace vox = cenda::voxel;
    if (set == nullptr || world == nullptr || count < 0 || (count > 0 && bindings == nullptr)) {
        return fail(MBS_ERR_ARG, "null set, world or bindings");
    }
    for (int32_t i = 0; i < count; i++) {
        const mbs_binding& b = bindings[i];
        if (b.stamp >= 0 && stamp_of(set, b.stamp) == nullptr) return MBS_ERR_ARG;
        if (b.model >= vox::kMaxModels || (b.stamp >= 0 && b.model < 0) || b.block > 65535
            || b.state_layer >= CV_MAX_LAYERS || b.state_value < 0 || b.state_value > 65535) {
            return fail(MBS_ERR_ARG, "a binding out of range");
        }
    }
    return guarded([&] {
        std::vector<std::shared_ptr<const vox::Model>> models(static_cast<size_t>(count));
        int32_t notable = 0;
        for (int32_t i = 0; i < count; i++) {
            mbs_binding& b = bindings[i];
            b.result = 0;
            if (b.stamp < 0) continue;
            bool cut = false;
            std::vector<cv_model_quad> made = quads(*stamp_of(set, b.stamp), b.look, &cut);
            if (vox::valid_model(made.data(), static_cast<int32_t>(made.size()))) {
                b.result = cut ? 1 : 0;
                models[static_cast<size_t>(i)] = vox::build_model(std::move(made));
            } else {
                b.result = fail(MBS_ERR_WORLD, cv_last_error());
            }
            if (b.result != 0) notable++;
        }
        const int32_t status = vox::mesh_config_edit(world, [&](vox::MeshConfig& config) {
            for (int32_t i = 0; i < count; i++) {
                const mbs_binding& b = bindings[i];
                if (b.result < 0) continue;
                if (b.stamp >= 0) vox::set_model(config, b.model, models[static_cast<size_t>(i)]);
                if (b.block < 0) continue;
                vox::bind_model(config, static_cast<uint16_t>(b.block), b.state_layer, static_cast<uint16_t>(b.state_value),
                                b.model);
            }
            return static_cast<int32_t>(CV_OK);
        });
        return status == CV_OK ? notable : fail(MBS_ERR_WORLD, cv_last_error());
    });
}

int32_t mbs_face_textures(const mbs_set* set, int32_t stamp, int32_t alpha_test, cv_face_tex out[6]) {
    const Stamp* of = stamp_of(set, stamp);
    if (of == nullptr || out == nullptr) return fail(MBS_ERR_ARG, "no such stamp, or nowhere to write to");
    if (cube(*of, out) == 0) return fail(MBS_ERR_ARG, "the stamp is no cube");
    for (int32_t side = 0; side < kSides; side++) out[side].flags = alpha_test != 0 ? CV_FACE_ALPHA_TEST : 0;
    return MBS_OK;
}

int32_t mbs_bind_faces(const mbs_set* set, int32_t stamp, int32_t alpha_test, cv_world* world, int32_t block) {
    cv_face_tex faces[kSides];
    if (world == nullptr || block < 0 || block > 65535) return fail(MBS_ERR_ARG, "null world, or block out of range");
    const int32_t status = mbs_face_textures(set, stamp, alpha_test, faces);
    if (status != MBS_OK) return status;
    return cv_block_faces_set(world, static_cast<uint16_t>(block), faces) == CV_OK ? static_cast<int32_t>(MBS_OK)
                                                                                 : fail(MBS_ERR_WORLD, cv_last_error());
}

// ---- straight from a mesh

int32_t mbs_is_upright(const mbs_mesh* mesh) {
    if (const char* why = problem(mesh); why != nullptr) return fail(MBS_ERR_ARG, why);
    return guarded([&] { return upright(*mesh) ? 1 : 0; });
}

int32_t mbs_steps(const mbs_mesh* mesh, mbs_step* out, int32_t cap) {
    if (const char* why = problem(mesh); why != nullptr) return fail(MBS_ERR_ARG, why);
    return guarded([&] {
        const Faces faces = classify(*mesh, 0.0F);
        std::vector<mbs_step> steps;
        for (size_t t = 0; t < faces.triangles(); t++) {
            if (faces.side[t] != kTop) continue;
            const float *a = faces.vertices[t * 3].position, *b = faces.vertices[t * 3 + 1].position,
                        *c = faces.vertices[t * 3 + 2].position;
            const float top = a[1] + 0.5F;
            if (top <= 0.0F) continue;  // it holds nothing up
            steps.push_back({std::min({a[0], b[0], c[0]}) + 0.5F, std::min({a[2], b[2], c[2]}) + 0.5F,
                             std::max({a[0], b[0], c[0]}) + 0.5F, std::max({a[2], b[2], c[2]}) + 0.5F, std::min(top, 1.0F)});
        }
        return hand_out(steps, out, cap);
    });
}

}  // extern "C"
