// The types behind mason/paint.h, shared by the translation units of this library.
#pragma once

#include "mason/paint.h"

#include "include/core/SkBitmap.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkColorFilter.h"
#include "include/core/SkFont.h"
#include "include/core/SkImage.h"
#include "include/core/SkPath.h"
#include "include/core/SkRefCnt.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"
#include "include/core/SkTypeface.h"
#include "include/effects/SkRuntimeEffect.h"
#include "include/gpu/ganesh/GrDirectContext.h"
#include "modules/skparagraph/include/FontCollection.h"
#include "modules/skparagraph/include/Paragraph.h"

#include <exception>
#include <memory>
#include <string>
#include <utility>
#include <variant>
#include <vector>

struct mp_surface {
    int32_t width = 0;
    int32_t height = 0;
    // Raster: the bitmap owns the pixels and the canvas draws straight into it (as Skija's Canvas(Bitmap)).
    SkBitmap bitmap;
    std::unique_ptr<SkCanvas> raster_canvas;
    // GL: a surface wrapping the host's framebuffer, and the host's textures drawn in this frame (gl_frame.cpp).
    sk_sp<SkSurface> gpu;
    sk_sp<GrDirectContext> gpu_context;
    struct Texture {
        uint32_t name;
        int32_t width, height, bottom_left;
        bool operator==(const Texture&) const = default;
    };
    std::vector<std::pair<Texture, sk_sp<SkImage>>> textures;

    SkCanvas* canvas() { return gpu ? gpu->getCanvas() : raster_canvas.get(); }
};

struct mp_object {
    std::variant<sk_sp<SkImage>, sk_sp<SkTypeface>, SkFont, SkPath, sk_sp<SkShader>, sk_sp<SkColorFilter>,
                 sk_sp<SkRuntimeEffect>, sk_sp<skia::textlayout::FontCollection>,
                 std::shared_ptr<skia::textlayout::Paragraph>> value;
};

namespace mason::paint {

inline thread_local std::string g_error;
constexpr int32_t kMaxSide = 16384;

// The Skia value inside an object, or null when it holds something else.
template <typename T>
const T* get(const mp_object* object) {
    return object == nullptr ? nullptr : std::get_if<T>(&object->value);
}

inline int32_t fail(int32_t code, std::string message) {
    g_error = std::move(message);
    return code;
}

template <typename T>
T* fail_null(std::string message) {
    g_error = std::move(message);
    return nullptr;
}

// Every entry point that can allocate runs inside this: no exception may cross the ABI.
template <typename Fn>
auto guarded(Fn&& fn, decltype(fn()) on_throw) -> decltype(fn()) {
    try {
        return fn();
    } catch (const std::exception& e) {
        g_error = e.what();
    } catch (...) {
        g_error = "unknown error";
    }
    return on_throw;
}

}  // namespace mason::paint
