// What the terrain ABI's files share: the context's definition, errors, exceptions kept inside.
#pragma once

#include "buffers.hpp"
#include "mason/terrain.h"

#include <exception>

struct mtr_context {
    mason::terrain::Context state;
};

namespace mason::terrain {

inline int32_t fail(int32_t code, const char* text) {
    set_error(text);
    return code;
}

// Drawing needs GL and meshes that are really there.
inline int32_t require_gl(const Context& context) {
    if (context.dry) return fail(MTR_ERR_STATE, "a dry context has nothing to draw");
    if (!gl::loaded()) return fail(MTR_ERR_GL, "GL is not loaded: call cx_gl_load with a current context first");
    return MTR_OK;
}

// Nothing a function throws (memory) may cross the C ABI.
template <typename F>
int32_t contained(F&& body) {
    try {
        return body();
    } catch (const std::exception& e) {
        return fail(MTR_ERR_MEMORY, e.what());
    }
}

}  // namespace mason::terrain
