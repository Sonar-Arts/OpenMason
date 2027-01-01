// MasonPaint (mp_*): Skia behind a C ABI. Contract in mason/paint.h. No exception leaves this file.
#include "paint_internal.hpp"

#include "include/core/SkColor.h"
#include "include/core/SkImageInfo.h"
#include "include/core/SkMilestone.h"

#include <cstddef>

#ifndef MASON_SKIA_RELEASE
#  error "MASON_SKIA_RELEASE is set by native/paint/CMakeLists.txt from cmake/MasonSkia.cmake"
#endif

using mason::paint::kMaxSide;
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
