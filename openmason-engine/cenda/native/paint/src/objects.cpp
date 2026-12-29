// Objects of mason/paint.h: images, typefaces, fonts, paths, shaders, filters, effects.
#include "paint_internal.hpp"

#include "include/codec/SkCodec.h"
#include "include/core/SkColorSpace.h"
#include "include/core/SkData.h"
#include "include/core/SkFontMetrics.h"
#include "include/core/SkFontMgr.h"
#include "include/core/SkPathBuilder.h"
#include "include/effects/SkGradient.h"
#include "include/effects/SkImageFilters.h"
#include "include/gpu/ganesh/GrBackendSurface.h"
#include "include/gpu/ganesh/SkImageGanesh.h"
#include "include/gpu/ganesh/gl/GrGLBackendSurface.h"
#include "include/gpu/ganesh/gl/GrGLTypes.h"

#if defined(_WIN32)
#  include "include/ports/SkTypeface_win.h"
#elif defined(__APPLE__)
#  include "include/ports/SkFontMgr_mac_ct.h"
#else
#  include "include/ports/SkFontMgr_empty.h"
#endif

#include <algorithm>
#include <vector>

using mason::paint::fail;
using mason::paint::fail_null;
using mason::paint::get;
using mason::paint::guarded;

namespace {

constexpr GrGLenum kGlTexture2d = 0x0DE1;
constexpr GrGLenum kGlRgba8 = 0x8058;

// Wraps a Skia object, or reports `what` when Skia returned none.
template <typename T>
mp_object* wrap(sk_sp<T> value, const char* what) {
    if (!value) return fail_null<mp_object>(std::string(what) + " failed");
    return new mp_object{std::move(value)};
}

SkImageInfo info_of(int32_t width, int32_t height, int32_t format) {
    const bool n32 = format == MP_N32_PREMUL || format == MP_N32_OPAQUE;
    const SkAlphaType alpha = format == MP_RGBA_UNPREMUL ? kUnpremul_SkAlphaType
        : format == MP_RGBA_OPAQUE || format == MP_N32_OPAQUE ? kOpaque_SkAlphaType : kPremul_SkAlphaType;
    return SkImageInfo::Make(width, height, n32 ? kN32_SkColorType : kRGBA_8888_SkColorType, alpha);
}

SkTileMode tile(int32_t mode) { return mode == 1 ? SkTileMode::kRepeat : SkTileMode::kClamp; }

// Only ever loads font bytes, never system fonts: on Linux that is FreeType alone, without Fontconfig.
const sk_sp<SkFontMgr>& font_manager() {
#if defined(_WIN32)
    static const sk_sp<SkFontMgr> manager = SkFontMgr_New_DirectWrite();
#elif defined(__APPLE__)
    static const sk_sp<SkFontMgr> manager = SkFontMgr_New_CoreText(nullptr);
#else
    static const sk_sp<SkFontMgr> manager = SkFontMgr_New_Custom_Empty();
#endif
    return manager;
}

}  // namespace

void mp_object_destroy(mp_object* object) { delete object; }

mp_object* mp_image_from_pixels(const uint8_t* pixels, int32_t width, int32_t height, int64_t row_bytes, int32_t format) {
    if (pixels == nullptr || width <= 0 || height <= 0 || row_bytes < static_cast<int64_t>(width) * 4) {
        return fail_null<mp_object>("mp_image_from_pixels: bad arguments");
    }
    return guarded([&]() -> mp_object* {
        const auto row = static_cast<size_t>(row_bytes);
        return wrap(SkImages::RasterFromData(info_of(width, height, format),
                                             SkData::MakeWithCopy(pixels, row * static_cast<size_t>(height)), row),
                    "mp_image_from_pixels");
    }, nullptr);
}

mp_object* mp_image_from_encoded(const uint8_t* data, int64_t size) {
    if (data == nullptr || size <= 0) return fail_null<mp_object>("mp_image_from_encoded: no bytes");
    return guarded([&]() -> mp_object* {
        return wrap(SkImages::DeferredFromEncodedData(SkData::MakeWithCopy(data, static_cast<size_t>(size))),
                    "mp_image_from_encoded");
    }, nullptr);
}

mp_object* mp_image_from_texture(mp_gl_context* context, uint32_t texture, int32_t width, int32_t height,
                                 int32_t bottom_left) {
    if (context == nullptr || texture == 0 || width <= 0 || height <= 0) {
        return fail_null<mp_object>("mp_image_from_texture: bad arguments");
    }
    return guarded([&]() -> mp_object* {
        GrGLTextureInfo info;
        info.fTarget = kGlTexture2d;
        info.fID = texture;
        info.fFormat = kGlRgba8;
        const GrBackendTexture backend = GrBackendTextures::MakeGL(width, height, skgpu::Mipmapped::kNo, info);
        return wrap(SkImages::BorrowTextureFrom(
                        context->context.get(), backend,
                        bottom_left != 0 ? kBottomLeft_GrSurfaceOrigin : kTopLeft_GrSurfaceOrigin,
                        kRGBA_8888_SkColorType, kPremul_SkAlphaType, SkColorSpace::MakeSRGB()),
                    "mp_image_from_texture");
    }, nullptr);
}

mp_object* mp_image_subset(const mp_object* image, int32_t x, int32_t y, int32_t width, int32_t height) {
    const auto* source = get<sk_sp<SkImage>>(image);
    if (source == nullptr) return fail_null<mp_object>("mp_image_subset: not an image");
    return guarded([&]() -> mp_object* {
        return wrap((*source)->makeSubset(nullptr, SkIRect::MakeXYWH(x, y, width, height), {}), "mp_image_subset");
    }, nullptr);
}

int32_t mp_image_size(const mp_object* image, int32_t* width, int32_t* height) {
    const auto* source = get<sk_sp<SkImage>>(image);
    if (source == nullptr || width == nullptr || height == nullptr) return fail(MP_ERR_ARG, "mp_image_size: not an image");
    *width = (*source)->width();
    *height = (*source)->height();
    return MP_OK;
}

int32_t mp_decode_pixels(const uint8_t* data, int64_t size, int32_t format, int32_t* width, int32_t* height,
                         uint8_t* out, int64_t capacity) {
    return mp_decode_frame(data, size, 0, format, width, height, nullptr, out, capacity);
}

int32_t mp_frame_count(const uint8_t* data, int64_t size) {
    if (data == nullptr || size <= 0) return fail(MP_ERR_ARG, "mp_frame_count: no bytes");
    return guarded([&]() -> int32_t {
        const auto codec = SkCodec::MakeFromData(SkData::MakeWithoutCopy(data, static_cast<size_t>(size)));
        return codec ? std::max(1, codec->getFrameCount()) : fail(MP_ERR_FORMAT, "mp_frame_count: not an image this Skia reads");
    }, MP_ERR_STATE);
}

int32_t mp_decode_frame(const uint8_t* data, int64_t size, int32_t frame, int32_t format, int32_t* width, int32_t* height,
                        int32_t* millis, uint8_t* out, int64_t capacity) {
    if (data == nullptr || size <= 0 || frame < 0 || width == nullptr || height == nullptr) {
        return fail(MP_ERR_ARG, "decoding an image: bad arguments");
    }
    return guarded([&]() -> int32_t {
        const std::unique_ptr<SkCodec> codec =
            SkCodec::MakeFromData(SkData::MakeWithoutCopy(data, static_cast<size_t>(size)));
        if (!codec) return fail(MP_ERR_FORMAT, "decoding an image: not one this Skia reads");
        if (frame > 0 && frame >= codec->getFrameCount()) return fail(MP_ERR_ARG, "decoding an image: no such frame");
        const SkImageInfo info = info_of(codec->dimensions().width(), codec->dimensions().height(), format);
        *width = info.width();
        *height = info.height();
        if (millis != nullptr) {
            SkCodec::FrameInfo about;
            *millis = codec->getFrameCount() > 1 && codec->getFrameInfo(frame, &about) ? about.fDuration : 0;
        }
        if (out == nullptr) return MP_OK;
        if (capacity < static_cast<int64_t>(info.minRowBytes()) * info.height()) {
            return fail(MP_ERR_ARG, "decoding an image: buffer too small");
        }
        SkCodec::Options options;
        options.fFrameIndex = frame;
        const SkCodec::Result result = codec->getPixels(info, out, info.minRowBytes(), frame > 0 ? &options : nullptr);
        return result == SkCodec::kSuccess ? static_cast<int32_t>(MP_OK)
            : fail(MP_ERR_FORMAT, std::string("decoding an image: ") + SkCodec::ResultToString(result));
    }, MP_ERR_STATE);
}

int32_t mp_image_read_pixels(const mp_object* image, int32_t format, uint8_t* out, int64_t capacity) {
    const auto* source = get<sk_sp<SkImage>>(image);
    if (source == nullptr || out == nullptr) return fail(MP_ERR_ARG, "mp_image_read_pixels: bad arguments");
    return guarded([&]() -> int32_t {
        const SkImageInfo info = info_of((*source)->width(), (*source)->height(), format);
        if (capacity < static_cast<int64_t>(info.minRowBytes()) * info.height()) {
            return fail(MP_ERR_ARG, "mp_image_read_pixels: buffer too small");
        }
        return (*source)->readPixels(nullptr, info, out, info.minRowBytes(), 0, 0)
            ? static_cast<int32_t>(MP_OK) : fail(MP_ERR_ARG, "mp_image_read_pixels: the image does not decode");
    }, MP_ERR_STATE);
}

mp_object* mp_typeface_from_data(const uint8_t* data, int64_t size) {
    if (data == nullptr || size <= 0) return fail_null<mp_object>("mp_typeface_from_data: no bytes");
    return guarded([&]() -> mp_object* {
        return wrap(font_manager()->makeFromData(SkData::MakeWithCopy(data, static_cast<size_t>(size))),
                    "mp_typeface_from_data");
    }, nullptr);
}

mp_object* mp_font_create(const mp_object* typeface, float size) {
    const auto* face = get<sk_sp<SkTypeface>>(typeface);
    if (face == nullptr) return fail_null<mp_object>("mp_font_create: not a typeface");
    return guarded([&]() -> mp_object* { return new mp_object{SkFont(*face, size)}; }, nullptr);
}

int32_t mp_font_style(mp_object* font, int32_t flags, float skew_x) {
    auto* f = font == nullptr ? nullptr : std::get_if<SkFont>(&font->value);
    if (f == nullptr) return fail(MP_ERR_ARG, "mp_font_style: not a font");
    f->setSubpixel((flags & MP_FONT_SUBPIXEL) != 0);
    f->setEmbolden((flags & MP_FONT_EMBOLDEN) != 0);
    f->setHinting((flags & MP_FONT_SLIGHT_HINTING) != 0 ? SkFontHinting::kSlight : SkFontHinting::kNormal);
    f->setSkewX(skew_x);
    return MP_OK;
}

int32_t mp_font_metrics(const mp_object* font, float out[2]) {
    const auto* f = get<SkFont>(font);
    if (f == nullptr || out == nullptr) return fail(MP_ERR_ARG, "mp_font_metrics: not a font");
    SkFontMetrics m;
    f->getMetrics(&m);
    out[0] = m.fAscent;
    out[1] = m.fDescent;
    return MP_OK;
}

float mp_font_measure(const mp_object* font, const char* utf8, int32_t length) {
    const auto* f = get<SkFont>(font);
    if (f == nullptr || utf8 == nullptr || length <= 0) return 0.0f;
    return f->measureText(utf8, static_cast<size_t>(length), SkTextEncoding::kUTF8);
}

int32_t mp_font_glyph(const mp_object* font, int32_t code_point) {
    const auto* f = get<SkFont>(font);
    return f == nullptr ? 0 : f->unicharToGlyph(code_point);
}

mp_object* mp_path_create(const uint8_t* verbs, int32_t verb_count, const float* points, int32_t point_floats) {
    if (verb_count < 0 || (verb_count > 0 && verbs == nullptr) || (point_floats > 0 && points == nullptr)) {
        return fail_null<mp_object>("mp_path_create: bad arguments");
    }
    return guarded([&]() -> mp_object* {
        SkPathBuilder path;
        int32_t at = 0;
        for (int32_t i = 0; i < verb_count; i++) {
            if (verbs[i] == 'Z') {
                path.close();
                continue;
            }
            if (at + 2 > point_floats) return fail_null<mp_object>("mp_path_create: too few points");
            const SkPoint p = SkPoint::Make(points[at], points[at + 1]);
            at += 2;
            if (verbs[i] == 'M') path.moveTo(p);
            else if (verbs[i] == 'L') path.lineTo(p);
            else return fail_null<mp_object>("mp_path_create: unknown verb");
        }
        return new mp_object{path.detach()};
    }, nullptr);
}

mp_object* mp_shader_image(const mp_object* image, int32_t tile_x, int32_t tile_y, int32_t sampling, const float* matrix) {
    const auto* source = get<sk_sp<SkImage>>(image);
    if (source == nullptr) return fail_null<mp_object>("mp_shader_image: not an image");
    return guarded([&]() -> mp_object* {
        SkMatrix local;
        if (matrix != nullptr) local.set9(matrix);
        const SkSamplingOptions options(sampling == 1 ? SkFilterMode::kLinear : SkFilterMode::kNearest);
        return wrap((*source)->makeShader(tile(tile_x), tile(tile_y), options, matrix != nullptr ? &local : nullptr),
                    "mp_shader_image");
    }, nullptr);
}

mp_object* mp_shader_radial(float cx, float cy, float radius, const uint32_t* argb, const float* positions, int32_t count) {
    if (argb == nullptr || positions == nullptr || count < 2) return fail_null<mp_object>("mp_shader_radial: bad arguments");
    return guarded([&]() -> mp_object* {
        const auto n = static_cast<size_t>(count);
        std::vector<SkColor4f> colors(n);
        for (size_t i = 0; i < n; i++) colors[i] = SkColor4f::FromColor(argb[i]);
        SkGradient::Interpolation interpolation;
        interpolation.fInPremul = SkGradient::Interpolation::InPremul::kYes;
        const SkGradient gradient(SkGradient::Colors(colors, {positions, n}, SkTileMode::kClamp), interpolation);
        return wrap(SkShaders::RadialGradient(SkPoint::Make(cx, cy), radius, gradient), "mp_shader_radial");
    }, nullptr);
}

mp_object* mp_effect_create(const char* sksl, int32_t length) {
    if (sksl == nullptr || length <= 0) return fail_null<mp_object>("mp_effect_create: no source");
    return guarded([&]() -> mp_object* {
        SkRuntimeEffect::Result result = SkRuntimeEffect::MakeForShader(SkString(sksl, static_cast<size_t>(length)));
        if (!result.effect) return fail_null<mp_object>(result.errorText.c_str());
        return new mp_object{std::move(result.effect)};
    }, nullptr);
}

int32_t mp_effect_uniform_size(const mp_object* effect) {
    const auto* e = get<sk_sp<SkRuntimeEffect>>(effect);
    return e == nullptr ? fail(MP_ERR_ARG, "mp_effect_uniform_size: not an effect")
                        : static_cast<int32_t>((*e)->uniformSize());
}

mp_object* mp_shader_effect(const mp_object* effect, const uint8_t* uniforms, int32_t size, const mp_object* child_shader) {
    const auto* e = get<sk_sp<SkRuntimeEffect>>(effect);
    if (e == nullptr || size < 0 || (size > 0 && uniforms == nullptr)) return fail_null<mp_object>("mp_shader_effect: bad arguments");
    return guarded([&]() -> mp_object* {
        const auto* child = get<sk_sp<SkShader>>(child_shader);
        sk_sp<SkShader> children[1] = {child != nullptr ? *child : nullptr};
        return wrap((*e)->makeShader(SkData::MakeWithCopy(uniforms, static_cast<size_t>(size)), children,
                                     child != nullptr ? 1 : 0),
                    "mp_shader_effect");
    }, nullptr);
}

mp_object* mp_color_filter_modulate(uint32_t argb) {
    return guarded([&]() -> mp_object* {
        return wrap(SkColorFilters::Blend(argb, SkBlendMode::kModulate), "mp_color_filter_modulate");
    }, nullptr);
}

mp_object* mp_image_filter_drop_shadow(float dx, float dy, float sigma, uint32_t argb) {
    return guarded([&]() -> mp_object* {
        return wrap(SkImageFilters::DropShadow(dx, dy, sigma, sigma, static_cast<SkColor>(argb), nullptr),
                    "mp_image_filter_drop_shadow");
    }, nullptr);
}
