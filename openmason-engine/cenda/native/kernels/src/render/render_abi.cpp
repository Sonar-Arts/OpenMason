// Cenda render (cx_*): the handshake, the per-thread error text and GL loading. The passes are
// in atmosphere.cpp and tonemap.cpp; include/cenda/render.h is the contract.

#include "cenda/render.h"

#include "gl_util.hpp"

#include <string>

using namespace cenda;

extern "C" {

int32_t cx_abi_version(void) { return CX_ABI_VERSION; }

const char* cx_last_error(void) { return render::last_error(); }

int32_t cx_gl_load(cx_gl_get_proc get_proc) {
    render::clear_error();
    if (get_proc == nullptr) {
        render::set_error("no proc-address function");
        return CX_ERR_ARG;
    }
    const char* missing = nullptr;
    if (!gl::load(get_proc, &missing)) {
        render::set_error(std::string("GL entry point missing: ") + (missing != nullptr ? missing : "?")
                          + " (is a GL 3.3 core context current?)");
        return CX_ERR_GL;
    }
    return CX_OK;
}

int32_t cx_gl_loaded(void) { return gl::loaded() ? 1 : 0; }

}  // extern "C"
