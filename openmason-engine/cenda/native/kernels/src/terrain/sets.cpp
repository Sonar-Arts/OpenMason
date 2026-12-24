// The terrain context and mesh sets (mtr_context, mtr_set; mason/terrain.h).

#include "../render/gl_guard.hpp"
#include "abi.hpp"
#include "region.hpp"

using namespace mason::terrain;
using mason::StateGuard;

namespace {

constexpr uint32_t kDrawResets =
    mason::kResetsVertexArray | mason::kResetsActiveTexture | mason::kResetsBuffers | mason::kResetsTextures;

}  // namespace

struct mtr_set {
    RegionSet regions;
    DrawList list;
    int32_t draws = 0;
    int32_t commands = 0;
};

extern "C" {

int32_t mtr_abi_version(void) { return MTR_ABI_VERSION; }

const char* mtr_last_error(void) { return last_error(); }

// ---- context ----------------------------------------------------------------------------------------------

mtr_context* mtr_context_create(int32_t flags, int32_t quad_unit) {
    if (quad_unit < 0 || quad_unit > 47) {
        set_error("the quad unit must be 0..47");
        return nullptr;
    }
    mtr_context* context = nullptr;
    contained([&] {
        context = new mtr_context();
        context->state.sparse = (flags & MTR_SPARSE) != 0;
        context->state.staging = (flags & MTR_STAGING) != 0;
        context->state.dry = (flags & MTR_DRY) != 0;
        context->state.quad_unit = quad_unit;
        return MTR_OK;
    });
    return context;
}

void mtr_context_destroy(mtr_context* context) { delete context; }

int32_t mtr_context_bytes(const mtr_context* context, int64_t out[2]) {
    if (context == nullptr || out == nullptr) return fail(MTR_ERR_ARG, "null context or output");
    out[0] = context->state.mesh_bytes;
    out[1] = context->state.ring.bytes();
    return MTR_OK;
}

// ---- mesh sets --------------------------------------------------------------------------------------------

mtr_set* mtr_set_create(mtr_context* context, int32_t format, int32_t index_bytes, int32_t pool) {
    mvr_arena policy;
    if (context == nullptr || format < MTR_LEGACY40 || format > MTR_WATERQUAD16
        || (index_bytes != 0 && index_bytes != 2 && index_bytes != 4) || mvr_pool_arena(pool, &policy) != 0) {
        set_error("null context, or an unknown format, index size or pool");
        return nullptr;
    }
    mtr_set* set = nullptr;
    contained([&] {
        set = new mtr_set{RegionSet(context->state, format, index_bytes, pool), {}, 0, 0};
        return MTR_OK;
    });
    return set;
}

void mtr_set_destroy(mtr_set* set) { delete set; }

mtr_mesh* mtr_set_add(mtr_set* set, const int64_t key[3], const int64_t origin[3], const void* vertices,
                      int32_t vertex_count, const void* indices, int32_t index_count) {
    if (set == nullptr || key == nullptr || origin == nullptr || vertices == nullptr || vertex_count <= 0) {
        set_error("null set, key, origin or vertices, or an empty mesh");
        return nullptr;
    }
    const bool indexed = set->regions.index_bytes() != 0;
    if (indexed ? indices == nullptr || index_count <= 0 : (vertex_count & 3) != 0) {
        set_error(indexed ? "the set's meshes have indices" : "the set's meshes are whole quads of 4 vertices");
        return nullptr;
    }
    StateGuard guard("terrain upload", mason::kResetsBuffers);
    mtr_mesh* mesh = nullptr;
    contained([&] {
        mesh = set->regions.add({key[0], key[1], key[2]}, origin_of(origin), vertices, vertex_count, indices, index_count,
                                Box{}, set);
        return MTR_OK;
    });
    return mesh;
}

int32_t mtr_mesh_remove(mtr_mesh* mesh) {
    if (mesh == nullptr) return fail(MTR_ERR_ARG, "null mesh");
    // The owner of a set's mesh is its set.
    static_cast<mtr_set*>(const_cast<void*>(mesh->owner))->list.remove(mesh);
    mesh->region->remove(mesh);
    return MTR_OK;
}

int32_t mtr_set_list(mtr_set* set, mtr_mesh* const* meshes, int32_t count, const double* eye) {
    if (set == nullptr || count < 0 || (meshes == nullptr && count > 0)) return fail(MTR_ERR_ARG, "null set or meshes");
    return contained([&] {
        set->list.clear();
        for (int32_t i = 0; i < count; i++) set->list.add(meshes[i]);
        if (eye != nullptr) set->list.sort_near_to_far(eye);
        return MTR_OK;
    });
}

int32_t mtr_set_draw(mtr_set* set, const int64_t origin[3]) {
    if (set == nullptr || origin == nullptr) return fail(MTR_ERR_ARG, "null set or origin");
    if (set->list.empty()) return MTR_OK;
    if (const int32_t e = require_gl(set->regions.context()); e != MTR_OK) return e;
    StateGuard guard("far terrain", kDrawResets);
    return contained([&] {
        set->list.draw(origin_of(origin), set->draws, set->commands);
        return MTR_OK;
    });
}

int32_t mtr_mesh_draw(mtr_mesh* mesh, const int64_t origin[3]) {
    if (mesh == nullptr || origin == nullptr) return fail(MTR_ERR_ARG, "null mesh or origin");
    if (const int32_t e = require_gl(mesh->region->context()); e != MTR_OK) return e;
    StateGuard guard("far terrain mesh", kDrawResets);
    return contained([&] {
        DrawBatch batch;
        mesh->region->append(*mesh, batch);
        mesh->region->bind(origin_of(origin));
        batch.draw(mesh->region->index_type());
        end_draws(mesh->region->context());
        return MTR_OK;
    });
}

int32_t mtr_set_trim(mtr_set* set) {
    if (set == nullptr) return fail(MTR_ERR_ARG, "null set");
    StateGuard guard("far terrain trim", mason::kResetsBuffers);
    return contained([&] {
        set->regions.trim();
        set->draws = set->commands = 0;
        return MTR_OK;
    });
}

int32_t mtr_set_stats_of(const mtr_set* set, mtr_set_stats* out) {
    if (set == nullptr || out == nullptr) return fail(MTR_ERR_ARG, "null set or output");
    *out = mtr_set_stats{};
    for (const Region* r : set->regions.regions()) {
        out->bytes += r->bytes();
        out->used_bytes += r->used_bytes();
        out->indices += r->index_count();
        out->copied_bytes += r->copied_bytes();
        out->meshes += r->mesh_count();
    }
    out->regions = static_cast<int32_t>(set->regions.regions().size());
    out->draws = set->draws;
    out->commands = set->commands;
    return MTR_OK;
}

int32_t mtr_mesh_info(const mtr_mesh* mesh, int64_t out[6]) {
    if (mesh == nullptr || out == nullptr) return fail(MTR_ERR_ARG, "null mesh or output");
    mesh->region->info(*mesh, out);
    return MTR_OK;
}

}  // extern "C"
