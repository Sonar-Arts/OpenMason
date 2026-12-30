// The terrain context (mtr_context; mason/terrain.h).

#include "abi.hpp"

using namespace mason::terrain;
extern "C" {

int32_t mtr_abi_version(void) { return MTR_ABI_VERSION; }

const char* mtr_last_error(void) { return last_error(); }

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

}  // extern "C"
