// What the model-drawing ABI's files share (mason/model_draw.h): errors, exceptions kept inside.
#pragma once

#include "../render/gl_api.hpp"
#include "mason/model_draw.h"

#include <cstdint>
#include <exception>
#include <memory>
#include <string>

namespace mason::model_draw {

namespace gl = cenda::gl;

void set_error(const std::string& text);

inline int32_t fail(int32_t code, const std::string& text) {
    set_error(text);
    return code;
}

inline int32_t require_gl() {
    if (gl::loaded()) return MMD_OK;
    return fail(MMD_ERR_GL, "GL is not loaded: call cx_gl_load with a current context first");
}

// Whether a part's bit is set; no bits = every part.
inline bool part_draws(const uint64_t* parts, int32_t words, int32_t part) {
    if (parts == nullptr) return true;
    return part / 64 < words && ((parts[part / 64] >> (part % 64)) & 1U) != 0;
}

// Nothing a function throws (memory) may cross the C ABI.
template <typename F>
int32_t contained(F&& body) {
    try {
        return body();
    } catch (const std::exception& e) {
        return fail(MMD_ERR_MEMORY, e.what());
    }
}

}  // namespace mason::model_draw
