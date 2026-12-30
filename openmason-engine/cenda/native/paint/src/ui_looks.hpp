// The engine's own looks on a Skia canvas: the stone surface and its panels and buttons, vector symbols, house text,
// the tooltip. Sizes are device pixels.
#pragma once

#include "geometry.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkFont.h"
#include "include/core/SkShader.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace mason::ui {

namespace palette {  // 0xAARRGGBB
inline constexpr uint32_t kTextPrimary = 0xFFF7F7F2, kTextShadow = 0xFF1A1A1A, kTextAccent = 0xFFFFCC55, kTextDisabled = 0xFF787878;
inline constexpr uint32_t kTextSecondary = 0xFFB8B8B0;
inline constexpr uint32_t kSliderFill = 0xFF6A82C8, kScrollbarTrack = 0xFF3C3C3C, kScrollbarThumb = 0xFF8C8C8C;
}  // namespace palette


// An anti-aliased fill, or a stroke when `stroke` is given.
SkPaint paint_of(uint32_t argb, std::optional<float> stroke = std::nullopt);
inline SkRect sk(const Rect& r) { return SkRect::MakeLTRB(r.x, r.y, r.right(), r.bottom()); }

void fill_rect(SkCanvas& c, const Rect& r, uint32_t color);
void stroke_rect(SkCanvas& c, const Rect& r, uint32_t color, float width);  // centred on the edge
void fill_rounded(SkCanvas& c, const Rect& r, float radius, uint32_t color);
void stroke_rounded(SkCanvas& c, const Rect& r, float radius, uint32_t color, float width);  // inside the edge

// --- Surfaces -----------------------------------------------------------------------------------------------

// Beveled, speckled stone with a rim and two soft shadows below it. The speckles are at the same places for the same rect.
struct Stone {
    uint32_t fill, border, highlight, shadow, drop_shadow, noise_dark, noise_light;
};
void stone(SkCanvas& c, const Rect& r, float radius, const Stone& s);

struct ButtonLook {
    static constexpr uint32_t kNormal = 0xFF4C4C4C, kHighlight = 0xFF626680, kDisabled = 0xFF333333;
    static constexpr float kRadius = 3;
};
void stone_button(SkCanvas& c, const Rect& r, float radius, uint32_t fill);
// Darker, translucent stone for windows over a 3D scene, all of it `alpha` strong. `accent`: a hairline inside the top edge.
void hud_frame(SkCanvas& c, const Rect& r, uint32_t accent, float alpha);
void hud_veil(SkCanvas& c, const Rect& r, float amount);  // over a frame that cannot be used now
// The engine's named -sb-surface; false when it has none of that name.
bool draw_surface(SkCanvas& c, std::string_view name, const Rect& r);

// --- Symbols ------------------------------------------------------------------------------------------------

enum class Symbol {
    kChevronUp, kChevronDown, kChevronLeft, kChevronRight, kPlus, kMinus, kCross, kCheck, kGear, kMagnifier, kWarning,
    kInfo, kStar, kLock, kPlay, kPause, kArrowUp, kArrowDown, kArrowLeft, kArrowRight, kHandPoint
};
std::optional<Symbol> find_symbol(std::string_view name);  // "chevron-up"
void draw_symbol(SkCanvas& c, Symbol symbol, const Rect& box, uint32_t color);

// --- Text ---------------------------------------------------------------------------------------------------

// `text` with typographic characters the font lacks (dashes, quotes, arrows, ...) as ASCII. Drawing and measuring
// both go through it, so a line is as wide as what it shows.
std::string fold_text(const SkFont& font, std::string_view text);
// Advance width.
float text_width(const SkFont& font, std::string_view text);

enum class TextAlign { kLeft, kCenter, kRight };
void draw_text(SkCanvas& c, std::string_view text, float x, float baseline, const SkFont& font, uint32_t color,
               TextAlign align = TextAlign::kLeft);
// -sb-text-effect: "none", "title" or the house shadow, whose colour follows the text's alpha unless one is given.
void draw_text(SkCanvas& c, std::string_view text, float x, float baseline, const SkFont& font, uint32_t color, TextAlign align,
               std::string_view effect, std::optional<uint32_t> shadow);

// Over a dark outline, for words without a frame behind them.
void draw_outlined(SkCanvas& c, std::string_view text, float x, float baseline, const SkFont& font, uint32_t color, TextAlign align, float outline);

// A one-line box at (x, y), kept on a width x height screen.
void draw_tooltip(SkCanvas& c, const SkFont& font, std::string_view text, float x, float y, int width, int height, float ui_scale);
inline constexpr float kTooltipFontSize = 18;

// --- Small parts ---------------------------------------------------------------------------------------------
// Laid out at `scale`; their fonts come at the size that has. Without a font they are drawn without text.

// A pill: a dot, a text and a dimmer one behind it.
struct Badge {
    Rect box;
    float scale, font_size;  // of the font before scaling
    uint32_t fill, ink;
    std::optional<uint32_t> outline;  // rim and text in this colour on a dark fill, instead of fill and ink
    uint32_t dot;                     // transparent: none
    std::string_view text, trailing;
};
void draw_badge(SkCanvas& c, const SkFont* font, const Badge& b);
float badge_width(const SkFont* font, const Badge& b);  // its height at least

void draw_button(SkCanvas& c, const SkFont* font, const Rect& r, float scale, uint32_t fill, uint32_t ink, std::string_view text);
// A label at the left, its value at the right.
void draw_stat_row(SkCanvas& c, const SkFont* font, const Rect& r, float scale, std::string_view label, std::string_view value);

// Colours are interpolated premultiplied; `at` rises from 0 to 1.
sk_sp<SkShader> radial_gradient(SkPoint centre, float radius, std::span<const uint32_t> argb, std::span<const float> at);

// --- Over the whole screen -----------------------------------------------------------------------------------

// Tinted edges: nothing up to `inner` (0 the centre, 1 the middle of an edge), then rising to `peak` just short of the corners.
struct Vignette {
    uint32_t color;  // its alpha is ignored
    float peak, inner;
};
// The scene has to stay readable: no layer, and no layers over each other, are more opaque than this.
inline constexpr float kVignetteMax = 0.45f;
void cap_vignettes(std::span<float> peaks);
void draw_vignettes(SkCanvas& c, float width, float height, std::vector<Vignette> layers);

// Of one bar, in whole pixels. amount: 0 hidden .. 1; fraction: of the screen's height.
float letterbox_height(float height, float amount, float fraction);
void draw_letterbox(SkCanvas& c, float width, float height, float amount, float fraction, uint32_t color);

}  // namespace mason::ui
