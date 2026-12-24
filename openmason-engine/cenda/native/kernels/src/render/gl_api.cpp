// The GL entry-point table (gl_api.hpp): resolved once through the host's proc-address
// function, then read by every render pass on the GL thread.

#include "gl_api.hpp"

#include <atomic>
#include <cstring>

namespace cenda::gl {

namespace {

Api g_api;
std::atomic<bool> g_loaded{false};
Api43 g_api43;
bool g_has43 = false;

// The context is current while the table loads, so its version and extensions can be asked.
int version_of(const Api& base) {
    GLint major = 0;
    GLint minor = 0;
    base.glGetIntegerv(0x821B, &major);
    base.glGetIntegerv(0x821C, &minor);
    return major * 10 + minor;
}

bool resolve43(GetProc get_proc, int version) {
    if (version < 43) return false;
    Api43 next;
#define CENDA_GL_RESOLVE(name, ret, params)                           \
    next.name = reinterpret_cast<ret(CENDA_GLAPI*) params>(get_proc(#name)); \
    if (next.name == nullptr) return false;
    CENDA_GL43_FUNCTIONS(CENDA_GL_RESOLVE)
#undef CENDA_GL_RESOLVE
    g_api43 = next;
    return true;
}

void resolve_optional(GetProc get_proc, int version, Api& next) {
    bool storage = version >= 44;
    bool sparse = false;
    GLint count = 0;
    next.glGetIntegerv(0x821D, &count);
    auto get_string = reinterpret_cast<const unsigned char*(CENDA_GLAPI*)(GLenum, GLuint)>(get_proc("glGetStringi"));
    for (GLint i = 0; get_string != nullptr && i < count; i++) {
        const auto* name = reinterpret_cast<const char*>(get_string(0x1F03, static_cast<GLuint>(i)));
        if (name == nullptr) continue;
        storage = storage || std::strcmp(name, "GL_ARB_buffer_storage") == 0;
        sparse = sparse || std::strcmp(name, "GL_ARB_sparse_buffer") == 0;
    }
    if (storage) next.glBufferStorage = reinterpret_cast<decltype(next.glBufferStorage)>(get_proc("glBufferStorage"));
    if (sparse && next.glBufferStorage != nullptr) {
        next.glBufferPageCommitmentARB =
            reinterpret_cast<decltype(next.glBufferPageCommitmentARB)>(get_proc("glBufferPageCommitmentARB"));
    }
}

}  // namespace

const Api& api() { return g_api; }

const Api43* api43() { return loaded() && g_has43 ? &g_api43 : nullptr; }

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
    const int version = version_of(next);
    resolve_optional(get_proc, version, next);
    g_api = next;
    g_has43 = resolve43(get_proc, version);
    g_loaded.store(true, std::memory_order_release);
    return true;
}

}  // namespace cenda::gl
