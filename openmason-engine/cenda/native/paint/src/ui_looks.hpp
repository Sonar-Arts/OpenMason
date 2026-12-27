// The engine's own looks on a Skia canvas: the stone surface and its panels and buttons, vector symbols, house text,
// the tooltip. Sizes are device pixels.
#pragma once

#include "geometry.hpp"

#include "include/core/SkCanvas.h"
#include "include/core/SkFont.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace mason::ui {

namespace palette {  // 0xAARRGGBB
inline constexpr uint32_t kTextPrimary = 0xFFF7F7F2, kTextShadow = 0xFF1A1A1A, kTextAccent = 0xFFFFCC55, kTextDisabled = 0xFF787878;
inline constexpr uint32_t kSliderFill = 0xFF6A82C8, kScrollbarTrack = 0xFF3C3C3C, kScrollbarThumb = 0xFF8C8C8C;
}  // namespace palette

// Java's Math.round(float): halves up, exact for every float.
inline float round_half_up(float v) { return static_cast<float>(std::floor(static_cast<double>(v) + 0.5)); }

// An anti-aliased fill, or a stroke when `stroke` is given.
SkPaint paint_of(uint32_t argb, std::optional<float> stroke = std::nullopt);
inline SkRect sk(const Rect& r) { return SkRect::MakeLTRB(r.x, r.y, r.right(), r.bottom()); }

void fill_rect(SkCanvas& c, const Rect& r, uint32_t color);
void stroke_rect(SkCanvas& c, const Rect& r, uint32_t color, float width);  // centred on the edge
void fill_rounded(SkCanvas& c, const Rect& r, float radius, uint32_t color);
void stroke_rounded(SkCanvas& c, const Rect& r, float radius, uint32_t color, float width);  // inside the edge

// --- Surfaces -----------------------------------------------------------------------------------------------

struct ButtonLook {
    static constexpr uint32_t kNormal = 0xFF4C4C4C, kHighlight = 0xFF626680, kDisabled = 0xFF333333;
    static constexpr float kRadius = 3;
};
void stone_button(SkCanvas& c, const Rect& r, float radius, uint32_t fill);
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
// Advance width. 0 for text with a character outside the basic plane, as the Java widgets measured it.
float text_width(const SkFont& font, std::string_view text);

enum class TextAlign { kLeft, kCenter, kRight };
void draw_text(SkCanvas& c, std::string_view text, float x, float baseline, const SkFont& font, uint32_t color,
               TextAlign align = TextAlign::kLeft);
// -sb-text-effect: "none", "title" or the house shadow, whose colour follows the text's alpha unless one is given.
void draw_text(SkCanvas& c, std::string_view text, float x, float baseline, const SkFont& font, uint32_t color, TextAlign align,
               std::string_view effect, std::optional<uint32_t> shadow);

// A one-line box at (x, y), kept on a width x height screen.
void draw_tooltip(SkCanvas& c, const SkFont& font, std::string_view text, float x, float y, int width, int height, float ui_scale);
inline constexpr float kTooltipFontSize = 18;

}  // namespace mason::ui
