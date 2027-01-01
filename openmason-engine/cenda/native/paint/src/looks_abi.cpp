// The engine's looks for hosts that paint themselves (mason/paint.h): one call each.
#include "paint_internal.hpp"
#include "ui_looks.hpp"

using mason::paint::get;
using mason::paint::guarded;
using namespace mason::ui;

namespace {

Rect rect(const float box[4]) { return {box[0], box[1], box[2], box[3]}; }
std::string_view text(const char* utf8, int32_t length) { return utf8 == nullptr || length <= 0 ? std::string_view() : std::string_view(utf8, static_cast<std::size_t>(length)); }

// Two texts, one directly behind the other.
std::pair<std::string_view, std::string_view> texts(const char* utf8, int32_t first, int32_t second) { return {text(utf8, first), text(utf8 == nullptr ? nullptr : utf8 + std::max(0, first), second)}; }

Badge badge(const mp_badge& b, const char* utf8, int32_t length, int32_t trailing) {
    const auto [label, behind] = texts(utf8, length, trailing);
    return {{b.x, b.y, b.width, b.height}, b.scale, b.font_size, b.fill, b.ink, b.outlined != 0 ? std::optional(b.outline) : std::nullopt, b.dot, label, behind};
}

template <typename Fn>
void draw(mp_surface* s, Fn&& fn) {
    guarded([&]() -> int32_t {
        fn(*s->canvas());
        return MP_OK;
    }, MP_ERR_STATE);
}

static_assert(static_cast<int>(Symbol::kChevronUp) == MP_CHEVRON_UP && static_cast<int>(Symbol::kGear) == MP_GEAR && static_cast<int>(Symbol::kPause) == MP_PAUSE &&
              static_cast<int>(Symbol::kHandPoint) == MP_HAND_POINT);

}  // namespace

void mp_draw_stone(mp_surface* s, const float box[4], float radius, const uint32_t argb[7]) {
    draw(s, [&](SkCanvas& c) { stone(c, rect(box), radius, {argb[0], argb[1], argb[2], argb[3], argb[4], argb[5], argb[6]}); });
}

void mp_draw_hud_frame(mp_surface* s, const float box[4], uint32_t accent, float alpha) {
    draw(s, [&](SkCanvas& c) { hud_frame(c, rect(box), accent, alpha); });
}

void mp_draw_hud_veil(mp_surface* s, const float box[4], float amount) {
    draw(s, [&](SkCanvas& c) { hud_veil(c, rect(box), amount); });
}

void mp_draw_symbol(mp_surface* s, int32_t symbol, const float box[4], uint32_t argb) {
    if (symbol < MP_CHEVRON_UP || symbol > MP_HAND_POINT) return;
    draw(s, [&](SkCanvas& c) { draw_symbol(c, static_cast<Symbol>(symbol), rect(box), argb); });
}

void mp_draw_label(mp_surface* s, const char* utf8, int32_t length, float x, float baseline, const mp_object* font, uint32_t argb, int32_t align, int32_t effect, uint32_t shadow,
                   float outline) {
    const auto* f = get<SkFont>(font);
    if (f == nullptr) return;
    const TextAlign at = align == 1 ? TextAlign::kCenter : align == 2 ? TextAlign::kRight : TextAlign::kLeft;
    draw(s, [&](SkCanvas& c) {
        const std::string_view shown = text(utf8, length);
        switch (effect) {
            case MP_TEXT_HOUSE: return draw_text(c, shown, x, baseline, *f, argb, at, "shadow", std::nullopt);
            case MP_TEXT_SHADOW: return draw_text(c, shown, x, baseline, *f, argb, at, "shadow", shadow);
            case MP_TEXT_OUTLINE: return draw_outlined(c, shown, x, baseline, *f, argb, at, outline);
            default: return draw_text(c, shown, x, baseline, *f, argb, at);
        }
    });
}

float mp_label_width(const mp_object* font, const char* utf8, int32_t length) {
    const auto* f = get<SkFont>(font);
    return f == nullptr ? 0 : guarded([&] { return text_width(*f, text(utf8, length)); }, 0.0f);
}

void mp_draw_badge(mp_surface* s, const mp_object* font, const mp_badge* b, const char* utf8, int32_t length, int32_t trailing) {
    draw(s, [&](SkCanvas& c) { draw_badge(c, get<SkFont>(font), badge(*b, utf8, length, trailing)); });
}

float mp_badge_width(const mp_object* font, const mp_badge* b, const char* utf8, int32_t length, int32_t trailing) {
    return guarded([&] { return badge_width(get<SkFont>(font), badge(*b, utf8, length, trailing)); }, 0.0f);
}

void mp_draw_button(mp_surface* s, const mp_object* font, const float box[4], float scale, int32_t state, const char* utf8, int32_t length) {
    const bool lit = state == MP_BUTTON_LIT, disabled = state == MP_BUTTON_DISABLED;
    draw(s, [&](SkCanvas& c) {
        draw_button(c, get<SkFont>(font), rect(box), scale, disabled ? ButtonLook::kDisabled : lit ? ButtonLook::kHighlight : ButtonLook::kNormal,
                    disabled ? palette::kTextDisabled : lit ? palette::kTextAccent : palette::kTextPrimary, text(utf8, length));
    });
}

void mp_draw_stat_row(mp_surface* s, const mp_object* font, const float box[4], float scale, const char* utf8, int32_t label, int32_t value) {
    const auto [left, right] = texts(utf8, label, value);
    draw(s, [&, l = left, r = right](SkCanvas& c) { draw_stat_row(c, get<SkFont>(font), rect(box), scale, l, r); });
}

static_assert(MP_VIGNETTE_MAX == kVignetteMax);

void mp_draw_vignettes(mp_surface* s, float w, float h, const uint32_t* argb, const float* peaks, const float* inner, int32_t count) {
    draw(s, [&](SkCanvas& c) {
        std::vector<Vignette> layers;
        for (int32_t i = 0; i < count; ++i) layers.push_back({argb[i], peaks[i], inner[i]});
        draw_vignettes(c, w, h, std::move(layers));
    });
}

void mp_cap_vignettes(float* peaks, int32_t count) { cap_vignettes({peaks, static_cast<std::size_t>(std::max(0, count))}); }

void mp_draw_letterbox(mp_surface* s, float w, float h, float amount, float fraction, uint32_t argb) {
    draw(s, [&](SkCanvas& c) { draw_letterbox(c, w, h, amount, fraction, argb); });
}

float mp_letterbox_height(float h, float amount, float fraction) { return letterbox_height(h, amount, fraction); }
