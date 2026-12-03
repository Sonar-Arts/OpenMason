// The GL entry-point table (gl_api.hpp): resolved once through the host's proc-address
// function, then read by every render pass on the GL thread.

#include "gl_api.hpp"

#include <atomic>

namespace cenda::gl {

namespace {

Api g_api;
std::atomic<bool> g_loaded{false};

}  // namespace

const Api& api() { return g_api; }

bool loaded() { return g_loaded.load(std::memory_order_acquire); }

bool load(GetProc get_proc, const char** missing) {
    Api next;
#define CENDA_GL_RESOLVE(name, ret, params)                                     \
    {                                                                            \
        auto proc = get_proc(#name);                                             \
        if (proc == nullptr) {                                                   \
            if (missing != nullptr) *missing = #name;                            \
            return false;                                                        \
        }                                                                        \
        next.name = reinterpret_cast<ret(CENDA_GLAPI*) params>(proc);            \
    }
    CENDA_GL_FUNCTIONS(CENDA_GL_RESOLVE)
#undef CENDA_GL_RESOLVE
    g_api = next;
    g_loaded.store(true, std::memory_order_release);
    return true;
}

}  // namespace cenda::gl
