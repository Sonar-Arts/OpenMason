// Frames on framebuffers of the host's GL context (mason/paint.h). Skia leaves GL as it likes: every entry into it here puts the host's state
// back, or resets it to the baseline.
#include "gl_state.hpp"
#include "paint_internal.hpp"

#include "include/core/SkColorSpace.h"
#include "include/gpu/ganesh/GrBackendSurface.h"
#include "include/gpu/ganesh/SkImageGanesh.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include "include/gpu/ganesh/gl/GrGLAssembleInterface.h"
#include "include/gpu/ganesh/gl/GrGLBackendSurface.h"
#include "include/gpu/ganesh/gl/GrGLDirectContext.h"
#include "include/gpu/ganesh/gl/GrGLInterface.h"
#include "include/gpu/ganesh/gl/GrGLTypes.h"

#include <algorithm>
#include <optional>

using mason::gl::State;
using mason::paint::fail;
using mason::paint::fail_null;
using mason::paint::g_error;
using mason::paint::guarded;
using mason::paint::kMaxSide;

struct mp_gl_context {
    sk_sp<GrDirectContext> skia;
    bool report;
};

struct mp_gl_state {
    State state;
};

struct mp_gl_frame {
    mp_gl_context* context;
    std::unique_ptr<mp_surface> surface;  // around the framebuffer of `target`
    mp_gl_target target{};
    std::optional<State> saved;
    bool open = false;
};

namespace {

constexpr GrGLenum kGlRgba8 = 0x8058, kGlTexture2d = 0x0DE1;

GrGLFuncPtr resolve_gl(void* ctx, const char name[]) {
    // Function pointers do not convert to void*: the host's getter travels behind a pointer to it.
    const mp_gl_get_proc get = *static_cast<const mp_gl_get_proc*>(ctx);
    return static_cast<GrGLFuncPtr>(get(name));
}

struct KeepState {
    const State state;
    ~KeepState() { state.restore(); }
};

// No MSAA, 8 stencil bits, RGBA8 tagged sRGB.
std::unique_ptr<mp_surface> wrap(GrDirectContext& skia, const mp_gl_target& t) {
    GrGLFramebufferInfo info;
    info.fFBOID = t.framebuffer;
    info.fFormat = kGlRgba8;
    auto surface = std::make_unique<mp_surface>();
    surface->width = t.width;
    surface->height = t.height;
    surface->gpu_context = sk_ref_sp(&skia);
    surface->gpu = SkSurfaces::WrapBackendRenderTarget(&skia, GrBackendRenderTargets::MakeGL(t.width, t.height, 0, 8, info),
                                                       t.top_left != 0 ? kTopLeft_GrSurfaceOrigin : kBottomLeft_GrSurfaceOrigin, kRGBA_8888_SkColorType, SkColorSpace::MakeSRGB(), nullptr);
    return surface->gpu ? std::move(surface) : nullptr;
}

bool same_surface(const mp_gl_target& a, const mp_gl_target& b) {
    return a.framebuffer == b.framebuffer && a.width == b.width && a.height == b.height && a.top_left == b.top_left;
}

// Null when Skia cannot show it.
SkImage* borrowed(mp_surface& s, const mp_surface::Texture& texture) {
    const auto known = std::ranges::find(s.textures, texture, &std::pair<mp_surface::Texture, sk_sp<SkImage>>::first);
    if (known != s.textures.end()) return known->second.get();
    GrGLTextureInfo info;
    info.fTarget = kGlTexture2d;
    info.fID = texture.name;
    info.fFormat = kGlRgba8;
    return s.textures.emplace_back(texture, SkImages::BorrowTextureFrom(s.gpu_context.get(), GrBackendTextures::MakeGL(texture.width, texture.height, skgpu::Mipmapped::kNo, info),
                                                                        texture.bottom_left != 0 ? kBottomLeft_GrSurfaceOrigin : kTopLeft_GrSurfaceOrigin, kRGBA_8888_SkColorType,
                                                                        kPremul_SkAlphaType, SkColorSpace::MakeSRGB())).second.get();
}

}  // namespace

// --- The host's GL state ------------------------------------------------------------------------------------------

int32_t mp_gl_load(mp_gl_get_proc get_proc) {
    if (get_proc == nullptr) return fail(MP_ERR_ARG, "mp_gl_load: null proc getter");
    return mason::gl::load(get_proc) ? static_cast<int32_t>(MP_OK) : fail(MP_ERR_GL, "mp_gl_load: the GL context lacks functions of OpenGL 3.3");
}

mp_gl_state* mp_gl_state_keep(void) {
    if (!mason::gl::loaded()) return fail_null<mp_gl_state>("mp_gl_state_keep: GL is not loaded");
    return guarded([] { return new mp_gl_state; }, nullptr);
}

void mp_gl_state_restore(mp_gl_state* state) {
    if (state == nullptr) return;
    state->state.restore();
    delete state;
}

// --- Skia's context -----------------------------------------------------------------------------------------------

mp_gl_context* mp_gl_context_create(mp_gl_get_proc get_proc, int32_t report) {
    if (mp_gl_load(get_proc) != MP_OK) return nullptr;
    return guarded([&]() -> mp_gl_context* {
        const KeepState keep;  // Skia sets GL up for itself
        const sk_sp<const GrGLInterface> gl = GrGLMakeAssembledInterface(&get_proc, resolve_gl);
        if (!gl) return fail_null<mp_gl_context>("mp_gl_context_create: no usable GL context is current");
        sk_sp<GrDirectContext> skia = GrDirectContexts::MakeGL(gl);
        if (!skia) return fail_null<mp_gl_context>("mp_gl_context_create: Skia refused the GL context");
        g_error.clear();
        return new mp_gl_context{std::move(skia), report != 0};
    }, nullptr);
}

void mp_gl_context_destroy(mp_gl_context* context) {
    if (context == nullptr) return;
    if (context->skia->abandoned()) {
        delete context;
        return;
    }
    const KeepState keep;
    delete context;
}

void mp_gl_context_abandon(mp_gl_context* context) {
    if (context != nullptr) context->skia->abandonContext();
}

// --- Frames -------------------------------------------------------------------------------------------------------

mp_gl_frame* mp_gl_frame_create(mp_gl_context* context) {
    if (context == nullptr) return fail_null<mp_gl_frame>("mp_gl_frame_create: null context");
    return guarded([&] { return new mp_gl_frame{.context = context, .surface = nullptr, .saved = std::nullopt}; }, nullptr);
}

void mp_gl_frame_destroy(mp_gl_frame* frame) {
    if (frame == nullptr) return;
    if (!frame->surface || frame->context->skia->abandoned()) {
        delete frame;
        return;
    }
    const KeepState keep;
    delete frame;
}

mp_surface* mp_gl_frame_begin(mp_gl_frame* frame, const mp_gl_target* target) {
    if (frame == nullptr || target == nullptr) return fail_null<mp_surface>("mp_gl_frame_begin: null argument");
    if (frame->open) return fail_null<mp_surface>("mp_gl_frame_begin: a frame is open");
    if (target->width <= 0 || target->height <= 0 || target->width > kMaxSide || target->height > kMaxSide) {
        return fail_null<mp_surface>("mp_gl_frame_begin: bad size " + std::to_string(target->width) + "x" + std::to_string(target->height));
    }
    return guarded([&]() -> mp_surface* {
        frame->saved.reset();
        if (target->after == MP_GL_RESTORE) frame->saved.emplace();
        GrDirectContext& skia = *frame->context->skia;
        if (!frame->surface || !same_surface(frame->target, *target)) {
            frame->surface.reset();
            frame->surface = wrap(skia, *target);
            if (!frame->surface) return fail_null<mp_surface>("mp_gl_frame_begin: Skia cannot wrap framebuffer " + std::to_string(target->framebuffer));
        }
        frame->target = *target;
        frame->open = true;
        skia.resetContext();  // others used GL since
        return frame->surface.get();
    }, nullptr);
}

int32_t mp_gl_frame_end(mp_gl_frame* frame) {
    if (frame == nullptr) return fail(MP_ERR_ARG, "mp_gl_frame_end: null frame");
    if (!frame->open) return MP_OK;
    frame->open = false;
    const int32_t flushed = guarded([&]() -> int32_t {
        GrDirectContext& skia = *frame->context->skia;
        skia.flushAndSubmit(frame->surface->gpu.get());
        frame->surface->textures.clear();
        skia.resetContext();
        return MP_OK;
    }, MP_ERR_STATE);
    if (frame->saved) frame->saved->restore();
    else mason::gl::reset_to_baseline(frame->target.framebuffer, frame->target.width, frame->target.height, frame->context->report);
    frame->saved.reset();
    return flushed;
}

void mp_draw_gl_texture(mp_surface* s, uint32_t texture, int32_t width, int32_t height, int32_t bottom_left, const float src[4], const float dst[4], int32_t sampling) {
    if (!s->gpu || texture == 0 || width <= 0 || height <= 0) return;
    guarded([&]() -> int32_t {
        if (const SkImage* image = borrowed(*s, {texture, width, height, bottom_left != 0 ? 1 : 0})) {
            s->canvas()->drawImageRect(image, SkRect::MakeLTRB(src[0], src[1], src[2], src[3]), SkRect::MakeLTRB(dst[0], dst[1], dst[2], dst[3]),
                                       SkSamplingOptions(sampling == 1 ? SkFilterMode::kLinear : SkFilterMode::kNearest), nullptr, SkCanvas::kStrict_SrcRectConstraint);
        }
        return MP_OK;
    }, MP_ERR_STATE);
}
