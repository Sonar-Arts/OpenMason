// The Mason frame graph (mason/frame.h, OpenMason #132): the order of a frame's passes, the scene
// copies they share and the GL state every one of them starts from. The host draws the passes.

#include "mason/frame.h"

#include "../render/gl_api.hpp"
#include "../render/gl_guard.hpp"
#include "../render/scene_copy.hpp"

#include <algorithm>
#include <cstring>
#include <new>
#include <string>
#include <vector>

namespace gl = cenda::gl;

namespace {

constexpr int32_t kSceneAll = MFG_SCENE_DEPTH | MFG_SCENE_COLOR;
constexpr int kGuardedUnits = 32;

thread_local std::string t_error;

int32_t fail(int32_t code, const std::string& text) {
    t_error = text;
    return code;
}

struct Pass {
    int32_t id;
    std::string name;
    int32_t reads;
    int32_t writes;
};

}  // namespace

struct mfg_graph {
    std::vector<Pass> passes;  // in frame order
    int32_t next_id = 0;

    // The frame being drawn.
    bool in_frame = false;
    size_t next = 0;         // the first position a pass may still begin at
    int32_t open = -1;       // position of the open pass, -1 between passes
    mfg_target target{};
    int32_t current = 0;     // MFG_SCENE_* whose copy matches the scene
    int32_t copies[2] = {0, 0};
    cenda::render::SceneCopy scene;
    bool scene_used = false;

    bool guard = false;
    gl::GLint samplers[kGuardedUnits] = {};
    std::string leaks;
};

namespace {

size_t position_of(const mfg_graph* g, const char* name) {
    size_t at = 0;
    while (at < g->passes.size() && g->passes[at].name != name) at++;
    return at;
}

int32_t check_declaration(const mfg_graph* g, const char* name, int32_t reads, int32_t writes) {
    if (g == nullptr || name == nullptr) return fail(MFG_ERR_ARG, "null graph or name");
    if (g->in_frame) return fail(MFG_ERR_STATE, "passes cannot be declared inside a frame");
    size_t length = std::strlen(name);
    if (length == 0 || length > MFG_MAX_NAME) {
        return fail(MFG_ERR_ARG, "a pass name must be 1.." + std::to_string(MFG_MAX_NAME) + " bytes");
    }
    if (((reads | writes) & ~kSceneAll) != 0) {
        return fail(MFG_ERR_ARG, std::string("pass '") + name + "' declares an unknown resource");
    }
    if (position_of(g, name) != g->passes.size()) {
        return fail(MFG_ERR_ARG, std::string("pass '") + name + "' is already declared");
    }
    return MFG_OK;
}

int32_t insert_at(mfg_graph* g, size_t at, const char* name, int32_t reads, int32_t writes) {
    try {
        g->passes.insert(g->passes.begin() + static_cast<std::ptrdiff_t>(at),
                         Pass{g->next_id, name, reads, writes});
    } catch (const std::bad_alloc&) {
        return fail(MFG_ERR_ALLOC, "out of memory");
    }
    return g->next_id++;
}

int32_t require_gl() {
    if (gl::loaded()) return MFG_OK;
    return fail(MFG_ERR_GL, "GL is not loaded: call cx_gl_load with a current context first");
}

void set_baseline(const mfg_graph* g) {
    const gl::Api& a = gl::api();
    const int32_t* vp = g->target.viewport;
    a.glBindFramebuffer(gl::FRAMEBUFFER, g->target.framebuffer);
    a.glViewport(vp[0], vp[1], vp[2], vp[3]);
    a.glDisable(gl::SCISSOR_TEST);
    a.glEnable(gl::DEPTH_TEST);
    a.glDepthFunc(gl::LESS);
    a.glDepthMask(gl::TRUE_);
    a.glDisable(gl::POLYGON_OFFSET_FILL);
    a.glDisable(gl::BLEND);
    a.glBlendFuncSeparate(gl::SRC_ALPHA, gl::ONE_MINUS_SRC_ALPHA, gl::SRC_ALPHA, gl::ONE_MINUS_SRC_ALPHA);
    a.glBlendEquationSeparate(gl::FUNC_ADD, gl::FUNC_ADD);
    a.glColorMask(gl::TRUE_, gl::TRUE_, gl::TRUE_, gl::TRUE_);
    a.glDisable(gl::CULL_FACE);
    a.glUseProgram(0);
    a.glBindVertexArray(0);
    a.glActiveTexture(gl::TEXTURE0);
}

void read_samplers(gl::GLint out[kGuardedUnits]) {
    const gl::Api& a = gl::api();
    gl::GLint active = 0;
    a.glGetIntegerv(gl::ACTIVE_TEXTURE, &active);
    for (int unit = 0; unit < kGuardedUnits; unit++) {
        a.glActiveTexture(gl::TEXTURE0 + static_cast<gl::GLenum>(unit));
        out[unit] = 0;
        a.glGetIntegerv(gl::SAMPLER_BINDING, &out[unit]);
    }
    a.glActiveTexture(static_cast<gl::GLenum>(active));
}

// What differs from the baseline now, and which samplers appeared since the pass began.
std::string read_leaks(const mfg_graph* g) {
    const gl::Api& a = gl::api();
    std::string text;
    auto leak = [&text](const std::string& what) {
        if (!text.empty()) text += "; ";
        text += what;
    };
    auto integer = [&a](gl::GLenum name) {
        gl::GLint value = 0;
        a.glGetIntegerv(name, &value);
        return value;
    };
    auto is = [&integer](gl::GLenum name, gl::GLenum expected) {
        return integer(name) == static_cast<gl::GLint>(expected);
    };

    const gl::GLint fbo = static_cast<gl::GLint>(g->target.framebuffer);
    if (integer(gl::DRAW_FRAMEBUFFER_BINDING) != fbo) leak("draw framebuffer");
    if (integer(gl::READ_FRAMEBUFFER_BINDING) != fbo) leak("read framebuffer");
    gl::GLint viewport[4] = {0, 0, 0, 0};
    a.glGetIntegerv(gl::VIEWPORT, viewport);
    if (!std::equal(viewport, viewport + 4, g->target.viewport)) leak("viewport");
    if (a.glIsEnabled(gl::SCISSOR_TEST) != 0) leak("scissor test on");
    if (a.glIsEnabled(gl::DEPTH_TEST) == 0) leak("depth test off");
    if (!is(gl::DEPTH_FUNC, gl::LESS)) leak("depth func");
    gl::GLboolean depth_mask = 1;
    a.glGetBooleanv(gl::DEPTH_WRITEMASK, &depth_mask);
    if (depth_mask == 0) leak("depth writes off");
    if (a.glIsEnabled(gl::POLYGON_OFFSET_FILL) != 0) leak("polygon offset on");
    if (a.glIsEnabled(gl::BLEND) != 0) leak("blending on");
    if (!is(gl::BLEND_SRC_RGB, gl::SRC_ALPHA) || !is(gl::BLEND_DST_RGB, gl::ONE_MINUS_SRC_ALPHA)
        || !is(gl::BLEND_SRC_ALPHA, gl::SRC_ALPHA) || !is(gl::BLEND_DST_ALPHA, gl::ONE_MINUS_SRC_ALPHA)) {
        leak("blend func");
    }
    if (!is(gl::BLEND_EQUATION_RGB, gl::FUNC_ADD) || !is(gl::BLEND_EQUATION_ALPHA, gl::FUNC_ADD)) {
        leak("blend equation");
    }
    gl::GLboolean color_mask[4] = {1, 1, 1, 1};
    a.glGetBooleanv(gl::COLOR_WRITEMASK, color_mask);
    if (color_mask[0] == 0 || color_mask[1] == 0 || color_mask[2] == 0 || color_mask[3] == 0) leak("colour mask");
    if (a.glIsEnabled(gl::CULL_FACE) != 0) leak("face culling on");

    gl::GLint samplers[kGuardedUnits];
    read_samplers(samplers);
    for (int unit = 0; unit < kGuardedUnits; unit++) {
        if (samplers[unit] != 0 && samplers[unit] != g->samplers[unit]) {
            leak("sampler " + std::to_string(samplers[unit]) + " on unit " + std::to_string(unit));
        }
    }
    return text;
}

}  // namespace

extern "C" {

int32_t mfg_abi_version(void) { return MFG_ABI_VERSION; }

const char* mfg_last_error(void) { return t_error.c_str(); }

mfg_graph* mfg_create(void) {
    t_error.clear();
    mfg_graph* graph = new (std::nothrow) mfg_graph();
    if (graph == nullptr) t_error = "out of memory";
    return graph;
}

int32_t mfg_add(mfg_graph* graph, const char* name, int32_t reads, int32_t writes) {
    t_error.clear();
    int32_t checked = check_declaration(graph, name, reads, writes);
    return checked != MFG_OK ? checked : insert_at(graph, graph->passes.size(), name, reads, writes);
}

int32_t mfg_insert(mfg_graph* graph, int32_t where, const char* anchor, const char* name, int32_t reads,
                   int32_t writes) {
    t_error.clear();
    int32_t checked = check_declaration(graph, name, reads, writes);
    if (checked != MFG_OK) return checked;
    if (anchor == nullptr || (where != MFG_BEFORE && where != MFG_AFTER)) {
        return fail(MFG_ERR_ARG, "null anchor, or neither MFG_BEFORE nor MFG_AFTER");
    }
    size_t at = position_of(graph, anchor);
    if (at == graph->passes.size()) {
        return fail(MFG_ERR_ARG, std::string("no pass '") + anchor + "' to insert '" + name + "' at");
    }
    return insert_at(graph, where == MFG_AFTER ? at + 1 : at, name, reads, writes);
}

int32_t mfg_remove(mfg_graph* graph, const char* name) {
    t_error.clear();
    if (graph == nullptr || name == nullptr) return fail(MFG_ERR_ARG, "null graph or name");
    if (graph->in_frame) return fail(MFG_ERR_STATE, "passes cannot be removed inside a frame");
    size_t at = position_of(graph, name);
    if (at == graph->passes.size()) return fail(MFG_ERR_ARG, std::string("no pass '") + name + "'");
    graph->passes.erase(graph->passes.begin() + static_cast<std::ptrdiff_t>(at));
    return MFG_OK;
}

int32_t mfg_find(const mfg_graph* graph, const char* name) {
    t_error.clear();
    if (graph == nullptr || name == nullptr) return fail(MFG_ERR_ARG, "null graph or name");
    size_t at = position_of(graph, name);
    if (at == graph->passes.size()) return fail(MFG_ERR_ARG, std::string("no pass '") + name + "'");
    return graph->passes[at].id;
}

int32_t mfg_order(const mfg_graph* graph, int32_t* out, int32_t capacity) {
    t_error.clear();
    if (graph == nullptr || capacity < 0 || (out == nullptr && capacity > 0)) {
        return fail(MFG_ERR_ARG, "null graph or output, or a negative capacity");
    }
    size_t n = std::min(graph->passes.size(), static_cast<size_t>(capacity));
    for (size_t i = 0; i < n; i++) out[i] = graph->passes[i].id;
    return static_cast<int32_t>(graph->passes.size());
}

int32_t mfg_frame_begin(mfg_graph* graph, const mfg_target* target) {
    t_error.clear();
    if (graph == nullptr || target == nullptr) return fail(MFG_ERR_ARG, "null graph or target");
    if (graph->in_frame) return fail(MFG_ERR_STATE, "a frame is already begun: call mfg_frame_end first");
    if (target->viewport[2] <= 0 || target->viewport[3] <= 0) return fail(MFG_ERR_ARG, "the viewport is empty");
    int32_t ready = require_gl();
    if (ready != MFG_OK) return ready;
    graph->target = *target;
    graph->in_frame = true;
    graph->next = 0;
    graph->open = -1;
    graph->current = 0;
    graph->copies[0] = graph->copies[1] = 0;
    return MFG_OK;
}

int32_t mfg_pass_begin(mfg_graph* graph, int32_t id) {
    t_error.clear();
    if (graph == nullptr) return fail(MFG_ERR_ARG, "null graph");
    if (!graph->in_frame) return fail(MFG_ERR_STATE, "a pass begun outside a frame");
    if (graph->open >= 0) {
        return fail(MFG_ERR_STATE, "pass '" + graph->passes[static_cast<size_t>(graph->open)].name
                                       + "' is still open: call mfg_pass_end first");
    }
    size_t at = 0;
    while (at < graph->passes.size() && graph->passes[at].id != id) at++;
    if (at == graph->passes.size()) return fail(MFG_ERR_ARG, "no pass has the id " + std::to_string(id));
    if (at < graph->next) {
        return fail(MFG_ERR_STATE, "pass '" + graph->passes[at].name + "' comes before one already run this frame");
    }
    int32_t ready = require_gl();
    if (ready != MFG_OK) return ready;
    graph->open = static_cast<int32_t>(at);
    graph->next = at + 1;
    set_baseline(graph);
    if (graph->guard) read_samplers(graph->samplers);
    return MFG_OK;
}

int32_t mfg_scene(mfg_graph* graph, int32_t wants, uint32_t out[2]) {
    t_error.clear();
    if (graph == nullptr || out == nullptr) return fail(MFG_ERR_ARG, "null graph or output");
    if (graph->open < 0) return fail(MFG_ERR_STATE, "scene copies are only handed out inside a pass");
    const Pass& pass = graph->passes[static_cast<size_t>(graph->open)];
    if ((wants & ~pass.reads) != 0) {
        return fail(MFG_ERR_ARG, "pass '" + pass.name + "' asks for a scene copy it did not declare as read");
    }
    int32_t ready = require_gl();
    if (ready != MFG_OK) return ready;

    const int32_t stale = wants & ~graph->current;
    if (stale != 0) {
        const mason::StateGuard guard("scene copy");
        const gl::Api& a = gl::api();
        gl::GLint draw = 0;
        gl::GLint read = 0;
        gl::GLint active = 0;
        gl::GLint bound = 0;
        a.glGetIntegerv(gl::DRAW_FRAMEBUFFER_BINDING, &draw);
        a.glGetIntegerv(gl::READ_FRAMEBUFFER_BINDING, &read);
        a.glGetIntegerv(gl::ACTIVE_TEXTURE, &active);
        a.glActiveTexture(gl::TEXTURE0);
        a.glGetIntegerv(gl::TEXTURE_BINDING_2D, &bound);
        // The scene, whatever target the pass has bound by now.
        a.glBindFramebuffer(gl::FRAMEBUFFER, graph->target.framebuffer);
        const gl::GLint rect[4] = {graph->target.viewport[0], graph->target.viewport[1],
                                   graph->target.viewport[2], graph->target.viewport[3]};
        graph->scene_used = true;
        if ((stale & MFG_SCENE_DEPTH) != 0) {
            graph->scene.copy_depth(rect, 0);
            graph->copies[0]++;
        }
        if ((stale & MFG_SCENE_COLOR) != 0) {
            graph->scene.copy_color(rect, 0);
            graph->copies[1]++;
        }
        a.glBindFramebuffer(gl::DRAW_FRAMEBUFFER, static_cast<gl::GLuint>(draw));
        a.glBindFramebuffer(gl::READ_FRAMEBUFFER, static_cast<gl::GLuint>(read));
        a.glBindTexture(gl::TEXTURE_2D, static_cast<gl::GLuint>(bound));
        a.glActiveTexture(static_cast<gl::GLenum>(active));
        graph->current |= stale;
    }
    out[0] = (wants & MFG_SCENE_DEPTH) != 0 ? graph->scene.depth_texture : 0;
    out[1] = (wants & MFG_SCENE_COLOR) != 0 ? graph->scene.color_texture : 0;
    return MFG_OK;
}

int32_t mfg_pass_end(mfg_graph* graph, int32_t wrote) {
    t_error.clear();
    if (graph == nullptr) return fail(MFG_ERR_ARG, "null graph");
    if (graph->open < 0) return fail(MFG_ERR_STATE, "no pass is open");
    const Pass& pass = graph->passes[static_cast<size_t>(graph->open)];
    if ((wrote & ~pass.writes) != 0) {
        return fail(MFG_ERR_ARG, "pass '" + pass.name + "' wrote a part of the scene it did not declare");
    }
    if (graph->guard) graph->leaks = read_leaks(graph);
    graph->current &= ~wrote;
    graph->open = -1;
    return MFG_OK;
}

int32_t mfg_frame_end(mfg_graph* graph) {
    t_error.clear();
    if (graph == nullptr) return fail(MFG_ERR_ARG, "null graph");
    if (!graph->in_frame) return fail(MFG_ERR_STATE, "no frame is begun");
    if (graph->open >= 0) {
        return fail(MFG_ERR_STATE,
                    "pass '" + graph->passes[static_cast<size_t>(graph->open)].name + "' is still open");
    }
    set_baseline(graph);
    graph->in_frame = false;
    return MFG_OK;
}

int32_t mfg_copies(const mfg_graph* graph, int32_t out[2]) {
    t_error.clear();
    if (graph == nullptr || out == nullptr) return fail(MFG_ERR_ARG, "null graph or output");
    out[0] = graph->copies[0];
    out[1] = graph->copies[1];
    return MFG_OK;
}

int64_t mfg_gpu_bytes(const mfg_graph* graph) {
    if (graph == nullptr) return 0;
    const int64_t pixels = static_cast<int64_t>(graph->scene.width) * graph->scene.height;
    return (graph->scene.depth_texture != 0 ? pixels * 4 : 0) + (graph->scene.color_texture != 0 ? pixels * 8 : 0);
}

int32_t mfg_guard(mfg_graph* graph, int32_t enable) {
    t_error.clear();
    if (graph == nullptr) return fail(MFG_ERR_ARG, "null graph");
    if (graph->open >= 0) return fail(MFG_ERR_STATE, "the guard cannot change inside a pass");
    graph->guard = enable != 0;
    graph->leaks.clear();
    return MFG_OK;
}

const char* mfg_leaks(const mfg_graph* graph) { return graph != nullptr ? graph->leaks.c_str() : ""; }

void mfg_destroy(mfg_graph* graph) {
    if (graph == nullptr) return;
    if (graph->scene_used && gl::loaded()) graph->scene.release();
    delete graph;
}

}  // extern "C"
