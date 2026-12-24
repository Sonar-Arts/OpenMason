// The Hi-Z pyramid (mason/cull.h). All GPU work: the depth is copied (or sampled where it lies) and
// reduced by compute; nothing is read back.

#include "pyramid.hpp"

#include "cull_kernels.hpp"
#include "mason/cull.h"

#include <algorithm>
#include <cstring>

namespace gl = cenda::gl;

namespace {

constexpr gl::GLuint kSeedUnit = 15;
constexpr gl::GLenum kDepthStencilAttachment = 0x821A;
constexpr gl::GLenum kComponentType = 0x8211;

// The sized format of the read framebuffer's depth (with stencil), 0 when it has none.
gl::GLenum source_format(gl::GLuint framebuffer) {
    const gl::Api& g = gl::api();
    const gl::GLenum depth = framebuffer == 0 ? gl::DEPTH : gl::DEPTH_ATTACHMENT;
    const gl::GLenum stencil = framebuffer == 0 ? gl::STENCIL : gl::STENCIL_ATTACHMENT;
    auto ask = [&g](gl::GLenum attachment, gl::GLenum name) {
        gl::GLint v = 0;
        g.glGetFramebufferAttachmentParameteriv(gl::READ_FRAMEBUFFER, attachment, name, &v);
        return v;
    };
    if (ask(depth, gl::FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE) == 0) return 0;
    const gl::GLint bits = ask(depth, gl::FRAMEBUFFER_ATTACHMENT_DEPTH_SIZE);
    if (bits == 0) return 0;
    const bool is_float = ask(depth, kComponentType) == static_cast<gl::GLint>(gl::FLOAT);
    const bool has_stencil = ask(stencil, gl::FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE) != 0
                             && ask(stencil, gl::FRAMEBUFFER_ATTACHMENT_STENCIL_SIZE) > 0;
    return static_cast<gl::GLenum>(mcl_depth_format(bits, is_float ? 1 : 0, has_stencil ? 1 : 0));
}

}  // namespace

bool mcl_pyramid::create(std::string& error) {
    if (!seed_.create("hiz seed", mason::cull::kSeed, error)
        || !reduce_.create("hiz reduce", mason::cull::kReduce, error)) {
        return false;
    }
    // Its own sampler: the caller's texture may compare, filter or lack mipmaps.
    const gl::Api43& g = *gl::api43();
    g.glGenSamplers(1, &sampler_);
    g.glSamplerParameteri(sampler_, gl::TEXTURE_COMPARE_MODE, gl::NONE);
    g.glSamplerParameteri(sampler_, gl::TEXTURE_MIN_FILTER, gl::NEAREST);
    g.glSamplerParameteri(sampler_, gl::TEXTURE_MAG_FILTER, gl::NEAREST);
    g.glSamplerParameteri(sampler_, gl::TEXTURE_WRAP_S, gl::CLAMP_TO_EDGE);
    g.glSamplerParameteri(sampler_, gl::TEXTURE_WRAP_T, gl::CLAMP_TO_EDGE);
    return true;
}

void mcl_pyramid::destroy() {
    if (gl::api43() == nullptr) return;
    const gl::Api& g = gl::api();
    if (buffer != 0) g.glDeleteBuffers(1, &buffer);
    if (sampler_ != 0) gl::api43()->glDeleteSamplers(1, &sampler_);
    if (copy_fbo_ != 0) g.glDeleteFramebuffers(1, &copy_fbo_);
    if (copy_ != 0) g.glDeleteTextures(1, &copy_);
}

// Leaves the copy's framebuffer bound for drawing.
void mcl_pyramid::copy_target(gl::GLenum format, int32_t w, int32_t h) {
    const gl::Api& g = gl::api();
    if (copy_fbo_ == 0) g.glGenFramebuffers(1, &copy_fbo_);
    g.glBindFramebuffer(gl::DRAW_FRAMEBUFFER, copy_fbo_);
    if (copy_ != 0 && copy_format_ == format && copy_width_ >= w && copy_height_ >= h) return;
    if (copy_ != 0) {
        // Off both points first: a packed format leaves a stencil attachment a depth-only one would keep.
        g.glFramebufferTexture2D(gl::DRAW_FRAMEBUFFER, kDepthStencilAttachment, gl::TEXTURE_2D, 0, 0);
        g.glDeleteTextures(1, &copy_);
    }
    copy_width_ = copy_format_ == format ? std::max(w, copy_width_) : w;
    copy_height_ = copy_format_ == format ? std::max(h, copy_height_) : h;
    copy_format_ = format;
    gl::GLint active = 0;
    gl::GLint bound = 0;
    g.glGetIntegerv(gl::ACTIVE_TEXTURE, &active);
    g.glActiveTexture(gl::TEXTURE0 + kSeedUnit);
    g.glGetIntegerv(gl::TEXTURE_BINDING_2D, &bound);
    g.glGenTextures(1, &copy_);
    g.glBindTexture(gl::TEXTURE_2D, copy_);
    gl::api43()->glTexStorage2D(gl::TEXTURE_2D, 1, format, copy_width_, copy_height_);
    g.glTexParameteri(gl::TEXTURE_2D, gl::TEXTURE_MIN_FILTER, static_cast<gl::GLint>(gl::NEAREST));
    g.glTexParameteri(gl::TEXTURE_2D, gl::TEXTURE_MAG_FILTER, static_cast<gl::GLint>(gl::NEAREST));
    g.glBindTexture(gl::TEXTURE_2D, static_cast<gl::GLuint>(bound));
    g.glActiveTexture(static_cast<gl::GLenum>(active));
    const bool packed = format == gl::DEPTH24_STENCIL8 || format == 0x8CAD;
    g.glFramebufferTexture2D(gl::DRAW_FRAMEBUFFER, packed ? kDepthStencilAttachment : gl::DEPTH_ATTACHMENT,
                             gl::TEXTURE_2D, copy_, 0);
    g.glDrawBuffer(gl::NONE);
}

void mcl_pyramid::from_framebuffer(gl::GLuint framebuffer, int32_t x, int32_t y, int32_t w, int32_t h,
                                   const float* vp) {
    valid = false;
    if (w <= 0 || h <= 0) return;
    const gl::Api& g = gl::api();
    gl::GLint read = 0;
    gl::GLint draw = 0;
    g.glGetIntegerv(gl::READ_FRAMEBUFFER_BINDING, &read);
    g.glGetIntegerv(gl::DRAW_FRAMEBUFFER_BINDING, &draw);
    const bool scissor = g.glIsEnabled(gl::SCISSOR_TEST) != 0;
    g.glBindFramebuffer(gl::READ_FRAMEBUFFER, framebuffer);
    const gl::GLenum format = source_format(framebuffer);
    if (format != 0) {
        copy_target(format, w, h);
        if (scissor) g.glDisable(gl::SCISSOR_TEST);
        g.glBlitFramebuffer(x, y, x + w, y + h, 0, 0, w, h, gl::DEPTH_BUFFER_BIT, gl::NEAREST);
        if (scissor) g.glEnable(gl::SCISSOR_TEST);
    }
    g.glBindFramebuffer(gl::READ_FRAMEBUFFER, static_cast<gl::GLuint>(read));
    g.glBindFramebuffer(gl::DRAW_FRAMEBUFFER, static_cast<gl::GLuint>(draw));
    if (format != 0) build(copy_, false, w, h, vp);
}

void mcl_pyramid::from_texture(gl::GLuint depth, int32_t w, int32_t h, const float* vp) {
    valid = false;
    if (w > 0 && h > 0 && depth != 0) build(depth, true, w, h, vp);
}

void mcl_pyramid::build(gl::GLuint depth, bool callers, int32_t w, int32_t h, const float* vp) {
    const gl::Api& g = gl::api();
    const gl::Api43& c = *gl::api43();
    width = w;
    height = h;
    levels = mcl_level_count(w, h);
    std::memcpy(view_projection, vp, sizeof view_projection);

    const int64_t needed = mcl_level_offset(w, h, levels) * static_cast<int64_t>(sizeof(float));
    if (buffer == 0 || needed > capacity_) {
        if (buffer != 0) g.glDeleteBuffers(1, &buffer);
        capacity_ = std::max(needed, capacity_ + capacity_ / 2);
        gl::GLint bound = 0;
        g.glGetIntegerv(gl::SHADER_STORAGE_BUFFER_BINDING, &bound);
        g.glGenBuffers(1, &buffer);
        g.glBindBuffer(gl::SHADER_STORAGE_BUFFER, buffer);
        g.glBufferData(gl::SHADER_STORAGE_BUFFER, static_cast<gl::GLsizeiptr>(capacity_), nullptr, gl::DYNAMIC_COPY);
        g.glBindBuffer(gl::SHADER_STORAGE_BUFFER, static_cast<gl::GLuint>(bound));
    }

    gl::GLint active = 0;
    gl::GLint texture = 0;
    gl::GLint sampler = 0;
    g.glGetIntegerv(gl::ACTIVE_TEXTURE, &active);
    g.glActiveTexture(gl::TEXTURE0 + kSeedUnit);
    g.glGetIntegerv(gl::TEXTURE_BINDING_2D, &texture);
    g.glGetIntegerv(gl::SAMPLER_BINDING, &sampler);
    g.glBindTexture(gl::TEXTURE_2D, depth);
    // Depth, not stencil, of a packed texture: the texture's state, which no sampler overrides.
    auto mode = static_cast<gl::GLint>(gl::DEPTH_COMPONENT);
    if (callers) {
        c.glGetTexParameteriv(gl::TEXTURE_2D, gl::DEPTH_STENCIL_TEXTURE_MODE, &mode);
        if (mode != static_cast<gl::GLint>(gl::DEPTH_COMPONENT)) {
            g.glTexParameteri(gl::TEXTURE_2D, gl::DEPTH_STENCIL_TEXTURE_MODE, static_cast<gl::GLint>(gl::DEPTH_COMPONENT));
        }
    }
    g.glBindSampler(kSeedUnit, sampler_);
    const int32_t dw = mcl_level_edge(w, 0);
    const int32_t dh = mcl_level_edge(h, 0);
    seed_.begin();
    g.glUniform1i(seed_.location("u_depth"), static_cast<gl::GLint>(kSeedUnit));
    g.glUniform2i(seed_.location("u_src_size"), w, h);
    g.glUniform2i(seed_.location("u_dst_size"), dw, dh);
    seed_.bind("pyramid", buffer);
    c.glDispatchCompute(static_cast<gl::GLuint>((dw + 7) / 8), static_cast<gl::GLuint>((dh + 7) / 8), 1);
    c.glMemoryBarrier(gl::SHADER_STORAGE_BARRIER_BIT);
    seed_.end();
    g.glBindSampler(kSeedUnit, static_cast<gl::GLuint>(sampler));
    if (mode != static_cast<gl::GLint>(gl::DEPTH_COMPONENT)) {
        g.glTexParameteri(gl::TEXTURE_2D, gl::DEPTH_STENCIL_TEXTURE_MODE, mode);
    }
    g.glBindTexture(gl::TEXTURE_2D, static_cast<gl::GLuint>(texture));
    g.glActiveTexture(static_cast<gl::GLenum>(active));

    reduce_.begin();
    reduce_.bind("pyramid", buffer);
    for (int32_t k = 1; k < levels; k++) {
        const int32_t lw = mcl_level_edge(w, k);
        const int32_t lh = mcl_level_edge(h, k);
        reduce_.set("src_offset", static_cast<uint32_t>(mcl_level_offset(w, h, k - 1)));
        reduce_.set("src_w", static_cast<uint32_t>(mcl_level_edge(w, k - 1)));
        reduce_.set("src_h", static_cast<uint32_t>(mcl_level_edge(h, k - 1)));
        reduce_.set("dst_offset", static_cast<uint32_t>(mcl_level_offset(w, h, k)));
        reduce_.set("dst_w", static_cast<uint32_t>(lw));
        reduce_.set("dst_h", static_cast<uint32_t>(lh));
        reduce_.dispatch(lw * lh);
        c.glMemoryBarrier(gl::SHADER_STORAGE_BARRIER_BIT);
    }
    reduce_.end();
    valid = true;
}
