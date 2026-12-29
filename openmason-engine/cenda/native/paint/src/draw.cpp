// Drawing calls of mason/paint.h: one Skia canvas call each.
#include "paint_internal.hpp"
#include "ui_looks.hpp"

#include "include/core/SkRRect.h"

using mason::paint::get;

namespace {

template <typename T>
sk_sp<T> ref(const mp_object* object) {
    const auto* value = get<sk_sp<T>>(object);
    return value != nullptr ? *value : nullptr;
}

SkPaint paint_of(const mp_paint* p) {
    SkPaint out;
    if (p == nullptr) return out;
    SkColor4f color = SkColor4f::FromColor(p->argb);
    color.fA = p->alpha;
    out.setColor4f(color);
    out.setAntiAlias((p->flags & MP_PAINT_AA) != 0);
    if ((p->flags & MP_PAINT_STROKE) != 0) out.setStyle(SkPaint::kStroke_Style);
    out.setStrokeWidth(p->stroke_width);
    out.setStrokeCap(static_cast<SkPaint::Cap>(p->flags >> MP_PAINT_CAP_SHIFT & 3u));
    out.setStrokeJoin(static_cast<SkPaint::Join>(p->flags >> MP_PAINT_JOIN_SHIFT & 3u));
    out.setShader(ref<SkShader>(p->shader));
    out.setColorFilter(ref<SkColorFilter>(p->color_filter));
    out.setImageFilter(ref<SkImageFilter>(p->image_filter));
    return out;
}

SkRect rect_of(const float r[4]) { return SkRect::MakeLTRB(r[0], r[1], r[2], r[3]); }

SkRRect rrect_of(const float r[4], const float radii[4]) {
    SkVector corners[4];
    for (int i = 0; i < 4; i++) corners[i] = SkVector::Make(radii[i], radii[i]);
    SkRRect out;
    out.setRectRadii(rect_of(r), corners);
    return out;
}

SkCanvas* canvas_of(const mp_surface* s) { return const_cast<mp_surface*>(s)->canvas(); }

}  // namespace

int32_t mp_save(mp_surface* s) { return s->canvas()->save(); }

int32_t mp_save_layer(mp_surface* s, const float* bounds, const mp_paint* paint) {
    const SkPaint p = paint_of(paint);
    const SkRect r = bounds != nullptr ? rect_of(bounds) : SkRect::MakeEmpty();
    return s->canvas()->saveLayer(bounds != nullptr ? &r : nullptr, paint != nullptr ? &p : nullptr);
}

int32_t mp_save_count(const mp_surface* s) { return canvas_of(s)->getSaveCount(); }
void mp_restore_to(mp_surface* s, int32_t count) { s->canvas()->restoreToCount(count); }
void mp_translate(mp_surface* s, float x, float y) { s->canvas()->translate(x, y); }
void mp_scale(mp_surface* s, float x, float y) { s->canvas()->scale(x, y); }
void mp_rotate(mp_surface* s, float degrees) { s->canvas()->rotate(degrees); }

void mp_concat(mp_surface* s, const float matrix[9]) {
    SkMatrix m;
    m.set9(matrix);
    s->canvas()->concat(m);
}

void mp_clip_rect(mp_surface* s, float l, float t, float r, float b, int32_t antialias) {
    s->canvas()->clipRect(SkRect::MakeLTRB(l, t, r, b), antialias != 0);
}

void mp_clip_rrect(mp_surface* s, const float rect[4], const float radii[4], int32_t antialias) {
    s->canvas()->clipRRect(rrect_of(rect, radii), antialias != 0);
}

void mp_clip_path(mp_surface* s, const mp_object* path, int32_t antialias) {
    if (const auto* p = get<SkPath>(path)) s->canvas()->clipPath(*p, antialias != 0);
}

int32_t mp_quick_reject(const mp_surface* s, float l, float t, float r, float b) {
    return canvas_of(s)->quickReject(SkRect::MakeLTRB(l, t, r, b)) ? 1 : 0;
}

void mp_clip_bounds(const mp_surface* s, float out[4]) {
    const SkRect r = canvas_of(s)->getLocalClipBounds();
    out[0] = r.fLeft;
    out[1] = r.fTop;
    out[2] = r.fRight;
    out[3] = r.fBottom;
}

void mp_draw_rect(mp_surface* s, float l, float t, float r, float b, const mp_paint* paint) {
    s->canvas()->drawRect(SkRect::MakeLTRB(l, t, r, b), paint_of(paint));
}

void mp_draw_rrect(mp_surface* s, const float rect[4], const float radii[4], const mp_paint* paint) {
    s->canvas()->drawRRect(rrect_of(rect, radii), paint_of(paint));
}

void mp_draw_circle(mp_surface* s, float cx, float cy, float radius, const mp_paint* paint) {
    s->canvas()->drawCircle(cx, cy, radius, paint_of(paint));
}

void mp_draw_line(mp_surface* s, float x0, float y0, float x1, float y1, const mp_paint* paint) {
    s->canvas()->drawLine(x0, y0, x1, y1, paint_of(paint));
}

void mp_draw_arc(mp_surface* s, float l, float t, float r, float b, float start, float sweep, int32_t pie,
                 const mp_paint* paint) {
    s->canvas()->drawArc(SkRect::MakeLTRB(l, t, r, b), start, sweep, pie != 0, paint_of(paint));
}

void mp_draw_path(mp_surface* s, const mp_object* path, const mp_paint* paint) {
    if (const auto* p = get<SkPath>(path)) s->canvas()->drawPath(*p, paint_of(paint));
}

void mp_draw_text(mp_surface* s, const char* utf8, int32_t length, float x, float y, const mp_object* font,
                  const mp_paint* paint) {
    const auto* f = get<SkFont>(font);
    if (f == nullptr || utf8 == nullptr || length <= 0) return;
    s->canvas()->drawSimpleText(utf8, static_cast<size_t>(length), SkTextEncoding::kUTF8, x, y, *f, paint_of(paint));
}

void mp_draw_image(mp_surface* s, const mp_object* image, const float src[4], const float dst[4], int32_t sampling,
                   const mp_paint* paint) {
    const auto* i = get<sk_sp<SkImage>>(image);
    if (i == nullptr) return;
    const SkPaint p = paint_of(paint);
    s->canvas()->drawImageRect(i->get(), rect_of(src), rect_of(dst),
                               SkSamplingOptions(sampling == 1 ? SkFilterMode::kLinear : SkFilterMode::kNearest),
                               paint != nullptr ? &p : nullptr, SkCanvas::kStrict_SrcRectConstraint);
}

void mp_draw_stone(mp_surface* s, const float box[4], float radius, const uint32_t argb[7]) {
    mason::ui::stone(*s->canvas(), {box[0], box[1], box[2], box[3]}, radius, {argb[0], argb[1], argb[2], argb[3], argb[4], argb[5], argb[6]});
}
