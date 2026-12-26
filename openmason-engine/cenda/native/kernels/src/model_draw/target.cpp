// Offscreen cells for thumbnails (mmd_target).

#include "abi.hpp"

#include "../render/gl_guard.hpp"

using namespace mason::model_draw;

struct mmd_target {
    gl::GLuint framebuffer = 0;
    gl::GLuint texture = 0;
    gl::GLuint depth = 0;
    int32_t width = 0;
    int32_t height = 0;
    bool open = false;
    mason::SplitGuard guard;

    // The host's, while a cell is open.
    gl::GLint draw_framebuffer = 0, read_framebuffer = 0;
    gl::GLint viewport[4] = {};
    gl::GLint scissor[4] = {};
    gl::GLfloat clear[4] = {};
    gl::GLboolean mask[4] = {};
    gl::GLboolean depth_mask = 0;
    gl::GLint depth_func = 0;
    gl::GLint blend[4] = {};
    bool scissored = false, tested = false, blended = false;

    void save();
    void restore() const;
    bool make(int32_t w, int32_t h);
    void destroy();
};

void mmd_target::save() {
    const gl::Api& g = gl::api();
    g.glGetIntegerv(gl::DRAW_FRAMEBUFFER_BINDING, &draw_framebuffer);
    g.glGetIntegerv(gl::READ_FRAMEBUFFER_BINDING, &read_framebuffer);
    g.glGetIntegerv(gl::VIEWPORT, viewport);
    g.glGetIntegerv(gl::SCISSOR_BOX, scissor);
    g.glGetFloatv(gl::COLOR_CLEAR_VALUE, clear);
    g.glGetBooleanv(gl::COLOR_WRITEMASK, mask);
    g.glGetBooleanv(gl::DEPTH_WRITEMASK, &depth_mask);
    g.glGetIntegerv(gl::DEPTH_FUNC, &depth_func);
    g.glGetIntegerv(gl::BLEND_SRC_RGB, &blend[0]);
    g.glGetIntegerv(gl::BLEND_DST_RGB, &blend[1]);
    g.glGetIntegerv(gl::BLEND_SRC_ALPHA, &blend[2]);
    g.glGetIntegerv(gl::BLEND_DST_ALPHA, &blend[3]);
    scissored = g.glIsEnabled(gl::SCISSOR_TEST) != 0;
    tested = g.glIsEnabled(gl::DEPTH_TEST) != 0;
    blended = g.glIsEnabled(gl::BLEND) != 0;
}

void mmd_target::restore() const {
    const gl::Api& g = gl::api();
    const auto set = [&](gl::GLenum what, bool on) { on ? g.glEnable(what) : g.glDisable(what); };
    g.glBindFramebuffer(gl::DRAW_FRAMEBUFFER, static_cast<gl::GLuint>(draw_framebuffer));
    g.glBindFramebuffer(gl::READ_FRAMEBUFFER, static_cast<gl::GLuint>(read_framebuffer));
    g.glViewport(viewport[0], viewport[1], viewport[2], viewport[3]);
    g.glScissor(scissor[0], scissor[1], scissor[2], scissor[3]);
    g.glClearColor(clear[0], clear[1], clear[2], clear[3]);
    g.glColorMask(mask[0], mask[1], mask[2], mask[3]);
    g.glDepthMask(depth_mask);
    g.glDepthFunc(static_cast<gl::GLenum>(depth_func));
    g.glBlendFuncSeparate(static_cast<gl::GLenum>(blend[0]), static_cast<gl::GLenum>(blend[1]),
                          static_cast<gl::GLenum>(blend[2]), static_cast<gl::GLenum>(blend[3]));
    set(gl::SCISSOR_TEST, scissored);
    set(gl::DEPTH_TEST, tested);
    set(gl::BLEND, blended);
}

bool mmd_target::make(int32_t w, int32_t h) {
    destroy();
    const gl::Api& g = gl::api();
    gl::GLint bound = 0;
    gl::GLint unpack = 0;
    gl::GLint renderbuffer = 0;
    g.glGetIntegerv(gl::TEXTURE_BINDING_2D, &bound);
    g.glGetIntegerv(gl::PIXEL_UNPACK_BUFFER_BINDING, &unpack);
    g.glGetIntegerv(gl::RENDERBUFFER_BINDING, &renderbuffer);
    g.glBindBuffer(gl::PIXEL_UNPACK_BUFFER, 0);  // a bound one would be read for the picture
    g.glGenTextures(1, &texture);
    g.glBindTexture(gl::TEXTURE_2D, texture);
    for (const gl::GLenum filter : {gl::TEXTURE_MIN_FILTER, gl::TEXTURE_MAG_FILTER}) {
        g.glTexParameteri(gl::TEXTURE_2D, filter, static_cast<gl::GLint>(gl::LINEAR));
    }
    for (const gl::GLenum wrap : {gl::TEXTURE_WRAP_S, gl::TEXTURE_WRAP_T}) {
        g.glTexParameteri(gl::TEXTURE_2D, wrap, static_cast<gl::GLint>(gl::CLAMP_TO_EDGE));
    }
    g.glTexImage2D(gl::TEXTURE_2D, 0, static_cast<gl::GLint>(gl::RGBA8), w, h, 0, gl::RGBA, gl::UNSIGNED_BYTE, nullptr);
    g.glGenRenderbuffers(1, &depth);
    g.glBindRenderbuffer(gl::RENDERBUFFER, depth);
    g.glRenderbufferStorage(gl::RENDERBUFFER, gl::DEPTH24_STENCIL8, w, h);
    g.glGenFramebuffers(1, &framebuffer);
    g.glBindFramebuffer(gl::FRAMEBUFFER, framebuffer);
    g.glFramebufferTexture2D(gl::FRAMEBUFFER, gl::COLOR_ATTACHMENT0, gl::TEXTURE_2D, texture, 0);
    g.glFramebufferRenderbuffer(gl::FRAMEBUFFER, gl::DEPTH_STENCIL_ATTACHMENT, gl::RENDERBUFFER, depth);
    const bool complete = g.glCheckFramebufferStatus(gl::FRAMEBUFFER) == gl::FRAMEBUFFER_COMPLETE;
    g.glBindRenderbuffer(gl::RENDERBUFFER, static_cast<gl::GLuint>(renderbuffer));
    g.glBindBuffer(gl::PIXEL_UNPACK_BUFFER, static_cast<gl::GLuint>(unpack));
    g.glBindTexture(gl::TEXTURE_2D, static_cast<gl::GLuint>(bound));
    if (!complete) {
        destroy();
        return false;
    }
    width = w;
    height = h;
    return true;
}

void mmd_target::destroy() {
    if (framebuffer == 0 && texture == 0) return;
    const gl::Api& g = gl::api();
    g.glDeleteFramebuffers(1, &framebuffer);
    g.glDeleteTextures(1, &texture);
    g.glDeleteRenderbuffers(1, &depth);
    framebuffer = texture = depth = 0;
    width = height = 0;
}

extern "C" {

mmd_target* mmd_target_create(void) {
    mmd_target* target = nullptr;
    contained([&] {
        target = new mmd_target();
        return MMD_OK;
    });
    return target;
}

void mmd_target_destroy(mmd_target* target) {
    if (target == nullptr) return;
    target->destroy();
    delete target;
}

int32_t mmd_target_begin(mmd_target* target, int32_t width, int32_t height, int32_t x, int32_t y, int32_t cell_width,
                         int32_t cell_height) {
    if (target == nullptr) return fail(MMD_ERR_ARG, "null target");
    if (target->open) return fail(MMD_ERR_STATE, "a cell of this target is open");
    if (width < 1 || height < 1 || cell_width < 1 || cell_height < 1 || x < 0 || y < 0 || x > width - cell_width
        || y > height - cell_height) {
        return fail(MMD_ERR_ARG, "a cell outside its target, or an empty one");
    }
    if (const int32_t e = require_gl(); e != MMD_OK) return e;
    target->guard.begin("thumbnail cell", 0, mason::kLeavesHostDraws | mason::kLeavesProgram | mason::kLeavesActiveTexture);
    target->save();
    const gl::Api& g = gl::api();
    const bool other = width != target->width || height != target->height;
    if (other && !target->make(width, height)) {
        target->restore();
        target->guard.end();
        return fail(MMD_ERR_GL, "the thumbnail framebuffer is incomplete");
    }
    g.glBindFramebuffer(gl::FRAMEBUFFER, target->framebuffer);
    g.glColorMask(1, 1, 1, 1);
    g.glDepthMask(1);
    g.glClearColor(0, 0, 0, 0);
    g.glDisable(gl::BLEND);
    if (other) {
        g.glDisable(gl::SCISSOR_TEST);
        g.glClear(gl::COLOR_BUFFER_BIT | gl::DEPTH_BUFFER_BIT);
    }
    g.glViewport(x, y, cell_width, cell_height);
    g.glEnable(gl::SCISSOR_TEST);
    g.glScissor(x, y, cell_width, cell_height);
    g.glClear(gl::COLOR_BUFFER_BIT | gl::DEPTH_BUFFER_BIT);
    g.glEnable(gl::DEPTH_TEST);
    g.glDepthFunc(gl::LESS);
    target->open = true;
    return MMD_OK;
}

int32_t mmd_target_end(mmd_target* target) {
    if (target == nullptr) return fail(MMD_ERR_ARG, "null target");
    if (!target->open) return fail(MMD_ERR_STATE, "no cell is open");
    target->restore();
    target->open = false;
    target->guard.end();
    return MMD_OK;
}

uint32_t mmd_target_texture(const mmd_target* target) { return target == nullptr ? 0 : target->texture; }

}  // extern "C"
