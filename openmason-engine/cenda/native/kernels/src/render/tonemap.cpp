// The final pass (cx_tonemap_*, include/cenda/render.h): the HDR scene to the display through
// exposure, the night (Purkinje) grade and the fitted ACES curve, all in postfx/tonemap.frag.
// Ported from the Java engine's ToneMapPass (OpenMason 21a677e2) under the Java feature freeze,
// GL call for GL call.

#include "cenda/render.h"

#include "gl_guard.hpp"
#include "gl_util.hpp"

#include <new>

using namespace cenda;
using namespace cenda::render;

struct cx_tonemap {
    FullscreenTriangle quad;
    gl::GLuint program = 0;
};

extern "C" {

cx_tonemap* cx_tonemap_create(const char* vert, const char* frag) {
    clear_error();
    if (vert == nullptr || frag == nullptr) {
        set_error("a shader source is missing");
        return nullptr;
    }
    if (!require_gl()) return nullptr;
    cx_tonemap* t = new (std::nothrow) cx_tonemap();
    if (t == nullptr) {
        set_error("out of memory");
        return nullptr;
    }
    const mason::StateGuard guard("tone map create");
    if (!t->quad.create()) {
        delete t;
        return nullptr;
    }
    t->program = link_program(vert, frag, "tonemap");
    if (t->program == 0) {
        t->quad.destroy();
        delete t;
        return nullptr;
    }
    return t;
}

int32_t cx_tonemap_draw(cx_tonemap* t, uint32_t scene_texture, float exposure, float night_adaptation) {
    clear_error();
    if (t == nullptr) {
        set_error("null tone map");
        return CX_ERR_ARG;
    }
    if (!require_gl()) return CX_ERR_GL;
    mason::StateGuard guard("tone map",
                            mason::kResetsDepth | mason::kResetsBlend | mason::kResetsActiveTexture
                                | mason::kResetsProgram | mason::kResetsVertexArray);
    guard.resets_unit(0);
    const gl::Api& g = gl::api();
    g.glDisable(gl::DEPTH_TEST);
    g.glDepthMask(gl::FALSE_);
    g.glDisable(gl::BLEND);
    g.glUseProgram(t->program);
    g.glActiveTexture(gl::TEXTURE0);
    g.glBindTexture(gl::TEXTURE_2D, scene_texture);
    uniform1i(t->program, "sceneColor", 0);
    uniform1f(t->program, "exposure", exposure);
    uniform1f(t->program, "nightAdaptation", night_adaptation);
    t->quad.draw();
    g.glUseProgram(0);
    g.glBindTexture(gl::TEXTURE_2D, 0);
    return CX_OK;
}

void cx_tonemap_destroy(cx_tonemap* t) {
    if (t == nullptr) return;
    if (gl::loaded()) {
        if (t->program != 0) gl::api().glDeleteProgram(t->program);
        t->quad.destroy();
    }
    delete t;
}

}  // extern "C"
