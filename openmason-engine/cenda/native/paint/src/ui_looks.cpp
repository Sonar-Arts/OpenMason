#include "ui_looks.hpp"

#include "include/core/SkPathBuilder.h"
#include "include/core/SkRRect.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>
#include <utility>

namespace mason::ui {

namespace {

constexpr double kRadians = 0.017453292519943295;

bool visible(uint32_t color) { return (color & 0xFF000000u) != 0; }
uint32_t with_alpha(uint32_t color, uint32_t alpha) { return alpha << 24 | (color & 0xFFFFFFu); }

// `color` with its alpha times `alpha` (0..1).
uint32_t fade(uint32_t color, float alpha) {
    return with_alpha(color, static_cast<uint32_t>(round_half_up(static_cast<float>(color >> 24) * std::clamp(alpha, 0.0f, 1.0f))));
}

SkRRect rounded(const Rect& r, float radius) {
    const SkVector corner = SkVector::Make(radius, radius);
    const SkVector corners[4] = {corner, corner, corner, corner};
    SkRRect out;
    out.setRectRadii(sk(r), corners);
    return out;
}

}  // namespace

SkPaint paint_of(uint32_t argb, std::optional<float> stroke) {
    SkPaint p;
    SkColor4f color = SkColor4f::FromColor(argb);
    color.fA = static_cast<float>(argb >> 24) * (1 / 255.0f);
    p.setColor4f(color);
    p.setAntiAlias(true);
    if (stroke) {
        p.setStyle(SkPaint::kStroke_Style);
        p.setStrokeWidth(*stroke);
    }
    return p;
}

void fill_rect(SkCanvas& c, const Rect& r, uint32_t color) { c.drawRect(sk(r), paint_of(color)); }
void stroke_rect(SkCanvas& c, const Rect& r, uint32_t color, float width) { c.drawRect(sk(r), paint_of(color, width)); }
void fill_rounded(SkCanvas& c, const Rect& r, float radius, uint32_t color) { c.drawRRect(rounded(r, radius), paint_of(color)); }

void stroke_rounded(SkCanvas& c, const Rect& r, float radius, uint32_t color, float width) {
    const float half = width / 2;
    c.drawRRect(rounded({r.x + half, r.y + half, r.width - width, r.height - width}, radius), paint_of(color, width));
}

// --- Surfaces -----------------------------------------------------------------------------------------------

namespace {

struct Stone {
    uint32_t fill, border, highlight, shadow, drop_shadow, noise_dark, noise_light;
};
constexpr Stone kPanel{0xFF6B6B6B, 0xFF1F1F1F, 0x38FFFFFF, 0x55000000, 0x66000000, 0x38000000, 0x22FFFFFF};
constexpr float kPanelRadius = 4;

// Rims are strokes of 1.5 px half a pixel inside the edge.
void rim(SkCanvas& c, const Rect& r, float radius, uint32_t color) {
    c.drawRRect(rounded({r.x + 0.5f, r.y + 0.5f, r.width - 1, r.height - 1}, radius), paint_of(color, 1.5f));
}

uint32_t hash(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7FEB352Du;
    x ^= x >> 15;
    x *= 0x846CA68Bu;
    return x ^ x >> 16;
}

bool inside_rounded(float px, float py, const Rect& r, float radius) {
    if (px < r.x || px > r.x + r.width || py < r.y || py > r.y + r.height) return false;
    if (radius <= 0) return true;
    const float dx = px - std::max(r.x + radius, std::min(px, r.x + r.width - radius));
    const float dy = py - std::max(r.y + radius, std::min(py, r.y + r.height - radius));
    return dx * dx + dy * dy <= radius * radius;
}

// Speckles at the same places for the same rect, on whole pixels so every render target rounds them alike. Those
// that would poke out of a corner are left out instead of clipped; their number is capped.
void noise(SkCanvas& c, const Rect& r, float radius, uint32_t dark, uint32_t light) {
    const auto count = static_cast<uint32_t>(std::clamp(std::trunc(r.width * r.height / 55.0f), 40.0f, 1200.0f));
    SkPaint paints[2] = {paint_of(dark), paint_of(light)};
    for (SkPaint& p : paints) p.setAntiAlias(false);
    for (uint32_t i = 0; i < count; i++) {
        const uint32_t h1 = hash(i * 0x27D4EB2Du), h2 = hash((i + 1) * 0x85EBCA6Bu ^ 0x9E3779B9u);
        const float x = std::floor(r.x + static_cast<float>(h1 & 0x7FFFu) / 32767.0f * r.width);
        const float y = std::floor(r.y + static_cast<float>(h2 & 0x7FFFu) / 32767.0f * r.height);
        const auto size = static_cast<float>(1 + (h1 >> 16 & 3u));
        if (!inside_rounded(x, y, r, radius) || !inside_rounded(x + size, y + size, r, radius)) continue;
        c.drawRect(SkRect::MakeLTRB(x, y, x + size, y + size), paints[h2 >> 17 & 1u]);
    }
}

void corner(SkPathBuilder& path, float cx, float cy, float radius, float from, float to) {
    constexpr int kSteps = 6;  // a 1 px stroke hides the facets
    for (int i = 1; i <= kSteps; i++) {
        const double t = static_cast<double>(from + (to - from) * static_cast<float>(i) / static_cast<float>(kSteps)) * kRadians;
        path.lineTo(static_cast<float>(static_cast<double>(cx) + static_cast<double>(radius) * std::cos(t)),
                    static_cast<float>(static_cast<double>(cy) + static_cast<double>(radius) * std::sin(t)));
    }
}

// A 1 px highlight along the top left and a shadow along the bottom right. Strokes that follow the corners, because
// clipping straight edges to a rounded rect flickered on the GPU.
void bevel(SkCanvas& c, const Rect& r, float outer_radius, uint32_t highlight, uint32_t shadow) {
    if (r.width < 3 || r.height < 3) return;
    const float x = r.x + 0.5f, y = r.y + 0.5f, w = r.width - 1, h = r.height - 1, radius = std::max(0.0f, outer_radius - 1);
    SkPathBuilder lit, dark;
    lit.moveTo(x, y + h - radius);
    lit.lineTo(x, y + radius);
    corner(lit, x + radius, y + radius, radius, 180, 270);
    lit.lineTo(x + w - radius, y);
    c.drawPath(lit.detach(), paint_of(highlight, 1.0f));
    dark.moveTo(x + radius, y + h);
    dark.lineTo(x + w - radius, y + h);
    corner(dark, x + w - radius, y + h - radius, radius, 90, 0);
    dark.lineTo(x + w, y + radius);
    c.drawPath(dark.detach(), paint_of(shadow, 1.0f));
}

void stone(SkCanvas& c, const Rect& r, float radius, const Stone& s) {
    const uint32_t alpha = s.drop_shadow >> 24;
    fill_rounded(c, {r.x + 1, r.y + 2, r.width, r.height}, radius, with_alpha(s.drop_shadow, alpha * 7 / 10));
    fill_rounded(c, {r.x + 2, r.y + 4, r.width, r.height}, radius, with_alpha(s.drop_shadow, alpha * 4 / 10));
    fill_rounded(c, r, radius, s.fill);
    noise(c, r, radius, s.noise_dark, s.noise_light);
    bevel(c, r, radius, s.highlight, s.shadow);
    rim(c, r, radius, s.border);
}

}  // namespace

void stone_button(SkCanvas& c, const Rect& r, float radius, uint32_t fill) {
    stone(c, r, radius, {fill, 0xFF141414, 0x3CFFFFFF, 0x60000000, 0x70000000, 0x38000000, 0x1CFFFFFF});
}

bool draw_surface(SkCanvas& c, std::string_view name, const Rect& r) {
    if (name == "panel") {
        stone(c, r, kPanelRadius, kPanel);
    } else if (name == "inset") {
        fill_rounded(c, r, 3, 0xFF1E1E1E);
        rim(c, r, 3, 0xFF0A0A0A);
    } else if (name == "button") {
        stone_button(c, r, ButtonLook::kRadius, ButtonLook::kNormal);
    } else if (name == "button-hover") {
        stone_button(c, r, ButtonLook::kRadius, ButtonLook::kHighlight);
    } else if (name == "button-disabled") {
        stone_button(c, r, ButtonLook::kRadius, ButtonLook::kDisabled);
    } else {
        return false;
    }
    return true;
}

// --- Symbols ------------------------------------------------------------------------------------------------

std::optional<Symbol> find_symbol(std::string_view name) {
    static constexpr std::array<std::string_view, 21> kNames{"chevron-up", "chevron-down", "chevron-left", "chevron-right", "plus",
        "minus", "cross", "check", "gear", "magnifier", "warning", "info", "star", "lock", "play", "pause", "arrow-up", "arrow-down",
        "arrow-left", "arrow-right", "hand-point"};
    const auto it = std::ranges::find(kNames, name);
    return it == kNames.end() ? std::nullopt : std::optional(static_cast<Symbol>(it - kNames.begin()));
}

void draw_symbol(SkCanvas& c, Symbol symbol, const Rect& box, uint32_t color) {
    if (box.width <= 0 || box.height <= 0 || !visible(color)) return;
    // Coordinates below are fractions of the side `s` from the centre.
    using Points = std::initializer_list<float>;
    const float s = std::min(box.width, box.height), cx = box.x + box.width / 2, cy = box.y + box.height / 2;
    const auto stroke = [&](float width) {
        SkPaint p = paint_of(color, width);
        p.setStrokeCap(SkPaint::kRound_Cap);
        p.setStrokeJoin(SkPaint::kRound_Join);
        return p;
    };
    const auto path = [&](Points points, bool closed) {
        SkPathBuilder b;
        for (const float* p = points.begin(); p != points.end(); p += 2) {
            const SkPoint at = SkPoint::Make(cx + p[0] * s, cy + p[1] * s);
            if (p == points.begin()) b.moveTo(at);
            else b.lineTo(at);
        }
        if (closed) b.lineTo(cx + points.begin()[0] * s, cy + points.begin()[1] * s);
        return b.detach();
    };
    const auto line = [&](Points points, float width = 0) { c.drawPath(path(points, false), stroke(width > 0 ? s * width : std::max(1.5f, s * 0.11f))); };
    const auto polygon = [&](Points points) { c.drawPath(path(points, true), paint_of(color)); };
    const auto block = [&](float x, float y, float w, float h) { fill_rect(c, {cx + x * s, cy + y * s, w * s, h * s}, color); };
    const auto dot = [&](float y, float r) { c.drawCircle(cx, cy + y * s, s * r, paint_of(color)); };
    const auto ring = [&](float at, float r, float width) { c.drawCircle(cx + at * s, cy + at * s, r * s, paint_of(color, s * width)); };

    switch (symbol) {
        case Symbol::kChevronUp: return line({-0.28f, 0.14f, 0, -0.14f, 0.28f, 0.14f});
        case Symbol::kChevronDown: return line({-0.28f, -0.14f, 0, 0.14f, 0.28f, -0.14f});
        case Symbol::kChevronLeft: return line({0.14f, -0.28f, -0.14f, 0, 0.14f, 0.28f});
        case Symbol::kChevronRight: return line({-0.14f, -0.28f, 0.14f, 0, -0.14f, 0.28f});
        case Symbol::kPlus: line({-0.3f, 0, 0.3f, 0}); return line({0, -0.3f, 0, 0.3f});
        case Symbol::kMinus: return line({-0.3f, 0, 0.3f, 0});
        case Symbol::kCross: line({-0.25f, -0.25f, 0.25f, 0.25f}); return line({0.25f, -0.25f, -0.25f, 0.25f});
        case Symbol::kCheck: return line({-0.28f, 0.02f, -0.08f, 0.22f, 0.3f, -0.2f});
        case Symbol::kGear: {
            ring(0, 0.26f, 0.13f);
            const float inner = 0.3f * s, outer = 0.44f * s;
            for (int i = 0; i < 8; i++) {
                const double a = (i * 45.0 + 22.5) * kRadians;
                const auto dx = static_cast<float>(std::cos(a)), dy = static_cast<float>(std::sin(a));
                SkPathBuilder tooth;
                tooth.moveTo(cx + dx * inner, cy + dy * inner);
                tooth.lineTo(cx + dx * outer, cy + dy * outer);
                c.drawPath(tooth.detach(), stroke(s * 0.11f));
            }
            return;
        }
        case Symbol::kMagnifier: ring(-0.09f, 0.22f, 0.09f); return line({0.09f, 0.09f, 0.32f, 0.32f}, 0.12f);
        case Symbol::kWarning:
            line({0, -0.34f, -0.36f, 0.26f, 0.36f, 0.26f, 0, -0.34f}, 0.09f);
            line({0, -0.14f, 0, 0.06f}, 0.09f);
            return dot(0.17f, 0.05f);
        case Symbol::kInfo: ring(0, 0.32f, 0.08f); line({0, -0.02f, 0, 0.18f}, 0.09f); return dot(-0.15f, 0.055f);
        case Symbol::kStar: {
            SkPathBuilder b;
            for (int i = 0; i <= 10; i++) {
                const double a = (-90.0 + i % 10 * 36.0) * kRadians, r = static_cast<double>((i % 2 == 0 ? 0.42f : 0.18f) * s);
                const SkPoint at = SkPoint::Make(cx + static_cast<float>(r * std::cos(a)), cy + static_cast<float>(r * std::sin(a)));
                if (i == 0) b.moveTo(at);
                else b.lineTo(at);
            }
            c.drawPath(b.detach(), paint_of(color));
            return;
        }
        case Symbol::kLock: {
            const float r = 0.15f * s, top = cy - 0.05f * s;
            SkPathBuilder shackle;
            for (int i = 0; i <= 10; i++) {
                const double a = (180.0 + 180.0 * i / 10) * kRadians;
                const SkPoint at = SkPoint::Make(cx + static_cast<float>(static_cast<double>(r) * std::cos(a)), top + static_cast<float>(static_cast<double>(r) * std::sin(a)));
                if (i == 0) shackle.moveTo(at);
                else shackle.lineTo(at);
            }
            c.drawPath(shackle.detach(), stroke(s * 0.08f));
            return fill_rounded(c, {cx - 0.22f * s, top, 0.44f * s, 0.38f * s}, 0.05f * s, color);
        }
        case Symbol::kPlay: return polygon({-0.22f, -0.3f, -0.22f, 0.3f, 0.34f, 0});
        case Symbol::kPause: block(-0.24f, -0.3f, 0.17f, 0.6f); return block(0.07f, -0.3f, 0.17f, 0.6f);
        case Symbol::kArrowUp: return polygon({0, -0.36f, 0.32f, -0.02f, 0.13f, -0.02f, 0.13f, 0.34f, -0.13f, 0.34f, -0.13f, -0.02f, -0.32f, -0.02f});
        case Symbol::kArrowDown: return polygon({0, 0.36f, -0.32f, 0.02f, -0.13f, 0.02f, -0.13f, -0.34f, 0.13f, -0.34f, 0.13f, 0.02f, 0.32f, 0.02f});
        case Symbol::kArrowLeft: return polygon({-0.36f, 0, -0.02f, -0.32f, -0.02f, -0.13f, 0.34f, -0.13f, 0.34f, 0.13f, -0.02f, 0.13f, -0.02f, 0.32f});
        case Symbol::kArrowRight: return polygon({0.36f, 0, 0.02f, 0.32f, 0.02f, 0.13f, -0.34f, 0.13f, -0.34f, -0.13f, 0.02f, -0.13f, 0.02f, -0.32f});
        case Symbol::kHandPoint:
            block(-0.40f, -0.16f, 0.14f, 0.40f);
            block(-0.24f, -0.22f, 0.34f, 0.50f);
            return block(0.06f, -0.22f, 0.36f, 0.17f);
    }
}

// --- Text ---------------------------------------------------------------------------------------------------

namespace {

// The ASCII stand-in of a typographic character; none when it has none.
std::optional<std::string_view> ascii_for(uint32_t c) {
    switch (c) {
        case 0x2212: case 0x2010: case 0x2011: case 0x2012: case 0x2013: case 0x2014: case 0x2015: case 0x2043: return "-";
        case 0x2026: return "...";
        case 0x00B1: return "+/-";
        case 0x00D7: return "x";
        case 0x00F7: case 0x2044: case 0x2215: return "/";
        case 0x00B0: return "deg";
        case 0x00B5: case 0x03BC: return "u";
        case 0x2018: case 0x2019: case 0x201B: case 0x2032: return "'";
        case 0x201C: case 0x201D: case 0x201E: case 0x201F: case 0x2033: return "\"";
        case 0x2022: case 0x00B7: case 0x2027: return "*";
        case 0x2192: return "->";
        case 0x2190: return "<-";
        case 0x2191: return "^";
        case 0x2193: return "v";
        case 0x2264: return "<=";
        case 0x2265: return ">=";
        case 0x2260: return "!=";
        case 0x2248: case 0x223C: return "~";
        case 0x2009: case 0x200A: case 0x202F: case 0x2007: case 0x2008: return " ";
        case 0x200B: case 0x200C: case 0x200D: case 0xFEFF: return "";
        default: return std::nullopt;
    }
}

// The character of 2 or 3 bytes at `at`; 0 for every other length (nothing longer has a stand-in).
std::pair<uint32_t, std::size_t> short_character(std::string_view s, std::size_t at) {
    const auto byte = [&](std::size_t i) { return static_cast<uint32_t>(static_cast<unsigned char>(s[i])); };
    const uint32_t lead = byte(at);
    if ((lead & 0xE0u) == 0xC0u && at + 1 < s.size()) return {(lead & 0x1Fu) << 6 | (byte(at + 1) & 0x3Fu), 2};
    if ((lead & 0xF0u) == 0xE0u && at + 2 < s.size()) return {(lead & 0x0Fu) << 12 | (byte(at + 1) & 0x3Fu) << 6 | (byte(at + 2) & 0x3Fu), 3};
    return {0, 1};
}

void draw_folded(SkCanvas& c, const std::string& text, float x, float baseline, const SkFont& font, uint32_t color) {
    c.drawSimpleText(text.data(), text.size(), SkTextEncoding::kUTF8, x, baseline, font, paint_of(color));
}

float folded_width(const SkFont& font, const std::string& text) {
    if (text.empty() || std::ranges::any_of(text, [](char ch) { return static_cast<unsigned char>(ch) >= 0xF0; })) return 0;
    return font.measureText(text.data(), text.size(), SkTextEncoding::kUTF8);
}

float aligned(const SkFont& font, const std::string& text, float x, TextAlign align) {
    return align == TextAlign::kLeft ? x : align == TextAlign::kCenter ? x - folded_width(font, text) / 2 : x - folded_width(font, text);
}

// A faint pass 2 px down-right, a crisp one 1 px, then the text.
void draw_shadowed(SkCanvas& c, const std::string& text, float x, float baseline, const SkFont& font, uint32_t color, uint32_t shadow) {
    draw_folded(c, text, x + 2, baseline + 2, font, with_alpha(shadow, (shadow >> 24) * 2 / 5));
    draw_folded(c, text, x + 1, baseline + 1, font, shadow);
    draw_folded(c, text, x, baseline, font, color);
}

}  // namespace

std::string fold_text(const SkFont& font, std::string_view text) {
    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size();) {
        if (static_cast<unsigned char>(text[i]) < 0x80) {
            out += text[i++];
            continue;
        }
        const auto [c, length] = short_character(text, i);
        const auto stand_in = ascii_for(c);
        if (stand_in && font.unicharToGlyph(static_cast<SkUnichar>(c)) == 0) out += *stand_in;
        else out += text.substr(i, length);
        i += length;
    }
    return out;
}

float text_width(const SkFont& font, std::string_view text) { return text.empty() ? 0 : folded_width(font, fold_text(font, text)); }

void draw_text(SkCanvas& c, std::string_view text, float x, float baseline, const SkFont& font, uint32_t color, TextAlign align) {
    if (text.empty()) return;
    const std::string shown = fold_text(font, text);
    draw_folded(c, shown, aligned(font, shown, x, align), baseline, font, color);
}

void draw_text(SkCanvas& c, std::string_view text, float x, float baseline, const SkFont& font, uint32_t color, TextAlign align,
               std::string_view effect, std::optional<uint32_t> shadow) {
    const bool title = effect == "title", plain = effect == "none";
    if (text.empty() || (!visible(color) && (title || plain || !shadow))) return;
    const std::string shown = fold_text(font, text);
    const float left = aligned(font, shown, x, align), alpha = static_cast<float>(color >> 24) / 255.0f;
    if (title) {
        // Three greys and a dark gold behind the text, 2 px apart at every scale.
        constexpr uint32_t kLayers[] = {0xC81E1E1E, 0xC8282828, 0xC83C3C3C, 0xFFDCB450};
        for (int i = 0; i < 4; i++) {
            const float offset = static_cast<float>(4 - i) * 2;
            draw_folded(c, shown, left + offset, baseline + offset, font, fade(kLayers[i], alpha));
        }
    } else if (!plain) {
        return draw_shadowed(c, shown, left, baseline, font, color, shadow.value_or(fade(palette::kTextShadow, alpha)));
    }
    draw_folded(c, shown, left, baseline, font, color);
}

void draw_tooltip(SkCanvas& c, const SkFont& font, std::string_view text, float x, float y, int width, int height, float ui_scale) {
    if (text.empty()) return;
    const std::string shown = fold_text(font, text);
    const float text_w = folded_width(font, shown), pad = 8 * ui_scale;
    const float w = text_w + pad * 2.5f, h = kTooltipFontSize + pad * 2;
    const float left = std::max(pad, std::min(x, static_cast<float>(width) - w - pad));
    const float top = std::max(pad, std::min(y, static_cast<float>(height) - h - pad));
    Stone look = kPanel;
    look.fill = 0xFF4E4E4E;
    stone(c, {left, top, w, h}, kPanelRadius, look);
    // Centres the capitals, 0.7 of the font size high. The passes are shifted before they are centred, which rounds
    // differently from draw_shadowed.
    const float centre = left + w / 2, baseline = top + h / 2 + kTooltipFontSize * 0.35f;
    draw_folded(c, shown, centre + 2 - text_w / 2, baseline + 2, font, with_alpha(palette::kTextShadow, 0xFF * 2 / 5));
    draw_folded(c, shown, centre + 1 - text_w / 2, baseline + 1, font, palette::kTextShadow);
    draw_folded(c, shown, centre - text_w / 2, baseline, font, palette::kTextPrimary);
}

}  // namespace mason::ui
