// MasonPaint (mp_*): Skia behind a C ABI. Contract in mason/paint.h. No exception leaves this file.
#include "paint_internal.hpp"

#include "include/core/SkColor.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkImageInfo.h"
#include "include/core/SkMilestone.h"
#include "include/gpu/ganesh/GrBackendSurface.h"
#include "include/gpu/ganesh/SkSurfaceGanesh.h"
#include "include/gpu/ganesh/gl/GrGLAssembleInterface.h"
#include "include/gpu/ganesh/gl/GrGLBackendSurface.h"
#include "include/gpu/ganesh/gl/GrGLDirectContext.h"
#include "include/gpu/ganesh/gl/GrGLInterface.h"
#include "include/gpu/ganesh/gl/GrGLTypes.h"

#include <cstddef>

#ifndef MASON_SKIA_RELEASE
#  error "MASON_SKIA_RELEASE is set by native/paint/CMakeLists.txt from cmake/MasonSkia.cmake"
#endif

namespace {

constexpr int32_t kMaxSide = 16384;
constexpr GrGLenum kGlRgba8 = 0x8058;  // GL_RGBA8

GrGLFuncPtr resolve_gl(void* ctx, const char name[]) {
    // Function pointers do not convert to void*: the host's getter travels behind a pointer to it.
    const mp_gl_get_proc get = *static_cast<const mp_gl_get_proc*>(ctx);
    return static_cast<GrGLFuncPtr>(get(name));
}

}  // namespace

using mason::paint::fail;
using mason::paint::fail_null;
using mason::paint::g_error;
using mason::paint::guarded;

int32_t mp_abi_version(void) { return MP_ABI_VERSION; }

const char* mp_last_error(void) { return g_error.c_str(); }

int32_t mp_skia_milestone(void) { return SK_MILESTONE; }

const char* mp_skia_release(void) { return MASON_SKIA_RELEASE; }

mp_surface* mp_raster_create(int32_t width, int32_t height) {
    if (width <= 0 || height <= 0 || width > kMaxSide || height > kMaxSide) {
        return fail_null<mp_surface>("mp_raster_create: bad size " + std::to_string(width) + "x" + std::to_string(height));
    }
    return guarded([&]() -> mp_surface* {
        auto surface = std::make_unique<mp_surface>();
        // N32, premultiplied, NO colour space: the raster reference surface (see mason/paint.h).
        if (!surface->bitmap.tryAllocPixels(SkImageInfo::MakeN32Premul(width, height))) {
            return fail_null<mp_surface>("mp_raster_create: out of memory");
        }
        surface->bitmap.eraseColor(SK_ColorTRANSPARENT);
        surface->raster_canvas = std::make_unique<SkCanvas>(surface->bitmap);
        surface->width = width;
        surface->height = height;
        g_error.clear();
        return surface.release();
    }, nullptr);
}

void mp_surface_destroy(mp_surface* surface) { delete surface; }

int32_t mp_surface_info(const mp_surface* surface, int32_t* width, int32_t* height, int32_t* row_bytes, int32_t* bgra) {
    if (surface == nullptr) return fail(MP_ERR_ARG, "mp_surface_info: null surface");
    if (width != nullptr) *width = surface->width;
    if (height != nullptr) *height = surface->height;
    if (row_bytes != nullptr) *row_bytes = surface->gpu ? 0 : static_cast<int32_t>(surface->bitmap.rowBytes());
    if (bgra != nullptr) *bgra = kN32_SkColorType == kBGRA_8888_SkColorType ? 1 : 0;
    return MP_OK;
}

int32_t mp_surface_clear(mp_surface* surface, uint32_t argb) {
    if (surface == nullptr) return fail(MP_ERR_ARG, "mp_surface_clear: null surface");
    return guarded([&]() -> int32_t {
        surface->canvas()->clear(static_cast<SkColor>(argb));
        return MP_OK;
    }, MP_ERR_STATE);
}

int32_t mp_surface_flush(mp_surface* surface) {
    if (surface == nullptr) return fail(MP_ERR_ARG, "mp_surface_flush: null surface");
    return guarded([&]() -> int32_t {
        if (surface->gpu && surface->gpu_context) surface->gpu_context->flushAndSubmit(surface->gpu.get());
        return MP_OK;
    }, MP_ERR_STATE);
}

int64_t mp_surface_read_pixels(mp_surface* surface, uint8_t* out, int64_t capacity) {
    if (surface == nullptr) return fail(MP_ERR_ARG, "mp_surface_read_pixels: null surface");
    const int64_t bytes = static_cast<int64_t>(surface->width) * surface->height * 4;
    if (out == nullptr || capacity < bytes) return fail(MP_ERR_ARG, "mp_surface_read_pixels: buffer too small");
    return guarded([&]() -> int64_t {
        const SkImageInfo info = SkImageInfo::MakeN32Premul(surface->width, surface->height);
        const size_t row = static_cast<size_t>(surface->width) * 4;
        const bool ok = surface->gpu ? surface->gpu->readPixels(info, out, row, 0, 0)
                                     : surface->bitmap.readPixels(info, out, row, 0, 0);
        if (!ok) return fail(MP_ERR_STATE, "mp_surface_read_pixels: Skia could not read the surface");
        return bytes;
    }, static_cast<int64_t>(MP_ERR_STATE));
}

void* mp_surface_pixels(mp_surface* surface) {
    return surface == nullptr || surface->gpu ? nullptr : surface->bitmap.getPixels();
}

uint32_t mp_surface_color_at(const mp_surface* surface, int32_t x, int32_t y) {
    if (surface == nullptr || surface->gpu || x < 0 || y < 0 || x >= surface->width || y >= surface->height) return 0;
    return surface->bitmap.getColor(x, y);
}

mp_gl_context* mp_gl_context_create(mp_gl_get_proc get_proc) {
    if (get_proc == nullptr) return fail_null<mp_gl_context>("mp_gl_context_create: null proc getter");
    return guarded([&]() -> mp_gl_context* {
        mp_gl_get_proc get = get_proc;
        const sk_sp<const GrGLInterface> gl = GrGLMakeAssembledInterface(&get, resolve_gl);
        if (!gl) return fail_null<mp_gl_context>("mp_gl_context_create: no usable GL context is current");
        sk_sp<GrDirectContext> context = GrDirectContexts::MakeGL(gl);
        if (!context) return fail_null<mp_gl_context>("mp_gl_context_create: Skia refused the GL context");
        g_error.clear();
        return new mp_gl_context{std::move(context)};
    }, nullptr);
}

void mp_gl_context_destroy(mp_gl_context* context) { delete context; }

void mp_gl_context_abandon(mp_gl_context* context) {
    if (context != nullptr) context->context->abandonContext();
}

int32_t mp_gl_context_reset(mp_gl_context* context) {
    if (context == nullptr) return fail(MP_ERR_ARG, "mp_gl_context_reset: null context");
    context->context->resetContext();
    return MP_OK;
}

mp_surface* mp_gl_surface_wrap(mp_gl_context* context, int32_t width, int32_t height, uint32_t framebuffer,
                               int32_t top_left) {
    if (context == nullptr) return fail_null<mp_surface>("mp_gl_surface_wrap: null context");
    if (width <= 0 || height <= 0 || width > kMaxSide || height > kMaxSide) {
        return fail_null<mp_surface>("mp_gl_surface_wrap: bad size " + std::to_string(width) + "x" + std::to_string(height));
    }
    return guarded([&]() -> mp_surface* {
        GrGLFramebufferInfo fbo;
        fbo.fFBOID = framebuffer;
        fbo.fFormat = kGlRgba8;
        // No MSAA, 8 stencil bits, RGBA8 tagged sRGB: what SkiaGlRenderer wraps.
        const GrBackendRenderTarget target = GrBackendRenderTargets::MakeGL(width, height, 0, 8, fbo);
        sk_sp<SkSurface> gpu = SkSurfaces::WrapBackendRenderTarget(
                context->context.get(), target, top_left != 0 ? kTopLeft_GrSurfaceOrigin : kBottomLeft_GrSurfaceOrigin,
                kRGBA_8888_SkColorType, SkColorSpace::MakeSRGB(), nullptr);
        if (!gpu) {
            g_error = "mp_gl_surface_wrap: Skia cannot wrap framebuffer " + std::to_string(framebuffer);
            return nullptr;
        }
        auto surface = std::make_unique<mp_surface>();
        surface->width = width;
        surface->height = height;
        surface->gpu = std::move(gpu);
        surface->gpu_context = context->context;
        g_error.clear();
        return surface.release();
    }, nullptr);
}
