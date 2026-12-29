#include "app/cards.hpp"

#include <imgui_internal.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

namespace mason::editor {

float points(float at_standard_size) { return at_standard_size * ImGui::GetFontSize() / 16.f; }

float eased(ImGuiID id, float target, float first, float rate) {
    float* stored = ImGui::GetStateStorage()->GetFloatRef(id, first);
    float current = *stored;
    const float dt = ImGui::GetIO().DeltaTime;
    if (dt <= 0.f || !std::isfinite(dt)) return current;
    if (!(rate > 0.f)) rate = 16.f;
    const float diff = target - current;
    if (std::abs(diff) <= 0.0005f) {
        *stored = target;
        return target;
    }
    current += diff * (1.f - std::exp(-rate * dt));
    if (std::abs(target - current) <= 0.0005f) current = target;
    *stored = current;
    return current;
}

namespace {

constexpr float kMaxTextWidth = std::numeric_limits<float>::max();
constexpr char kEllipsis[] = "...";
constexpr float kFontHeight = 1.32f;  // of the editor's font, for letters of size 1

// The size of letters, as Java's painter counts it. ImGui's is the height of the whole line.
float letters(float size) { return points(size * kFontHeight); }

struct Palette {
    ImVec4 background;
    ImVec4 surface;
    ImVec4 surface_hover;
    ImVec4 accent;
    ImVec4 text;
    ImVec4 dim;
    ImVec4 faint;
    ImVec4 border;
    ImVec4 strong;
    ImVec4 separator;
    ImVec4 badge;
};

ImVec4 with_alpha(ImVec4 c, float alpha) {
    c.w = std::clamp(alpha, 0.f, 1.f);
    return c;
}

ImVec4 mix(ImVec4 from, ImVec4 to, float t) {
    t = std::clamp(t, 0.f, 1.f);
    return {from.x + (to.x - from.x) * t, from.y + (to.y - from.y) * t,
            from.z + (to.z - from.z) * t, from.w + (to.w - from.w) * t};
}

ImVec4 shade(ImVec4 c, float amount) {
    amount = std::clamp(amount, -1.f, 1.f);
    if (amount >= 0.f) {
        return {c.x + (1.f - c.x) * amount, c.y + (1.f - c.y) * amount, c.z + (1.f - c.z) * amount, c.w};
    }
    const float f = -amount;
    return {c.x * (1.f - f), c.y * (1.f - f), c.z * (1.f - f), c.w};
}

ImU32 u32(ImVec4 c) { return ImGui::GetColorU32(c); }

// What lies directly on the page and is not opaque comes out darker in the Java editor.
ImU32 quiet(ImVec4 c) { return u32({c.x * c.w, c.y * c.w, c.z * c.w, c.w}); }

// Between two rows of pixels, as there: half of it on each.
void hairline(ImDrawList* draw, float left, float right, float cy, ImVec4 color) {
    color.w *= 0.5f;
    const float middle = std::round(cy);
    draw->AddRectFilled({left, middle - points(1.f)}, {right, middle + points(1.f)}, quiet(color));
}

Palette capture_palette() {
    const ImGuiStyle& style = ImGui::GetStyle();
    Palette p{};
    p.background = style.Colors[ImGuiCol_WindowBg];
    p.surface = style.Colors[ImGuiCol_FrameBg];
    p.surface_hover = style.Colors[ImGuiCol_FrameBgHovered];
    p.accent = style.Colors[ImGuiCol_HeaderActive];
    p.accent.w = 1.f;
    p.text = style.Colors[ImGuiCol_Text];
    p.dim = style.Colors[ImGuiCol_TextDisabled];
    p.faint = p.text;
    p.faint.w = 0.35f;
    p.border = style.Colors[ImGuiCol_Border];
    if (p.border.w < 0.04f) {
        p.border = shade(p.surface, 0.25f);
        p.border.w = 0.5f;
    }
    p.strong = style.Colors[ImGuiCol_HeaderActive];
    p.strong.w = 0.85f;
    p.separator = style.Colors[ImGuiCol_Separator];
    p.badge = shade(p.surface, 0.10f);
    return p;
}

std::string_view view(const std::string& text) { return {text.data(), text.size()}; }

float text_width(ImFont* font, float size, std::string_view text) {
    if (text.empty()) return 0.f;
    return font->CalcTextSizeA(size, kMaxTextWidth, 0.f, text.data(), text.data() + text.size()).x;
}

float font_height(ImFont* font, float size) { return font->CalcTextSizeA(size, kMaxTextWidth, 0.f, "Ag").y; }
float line_height(float size) { return size * 1.35f / kFontHeight; }

std::size_t utf8_next(std::string_view text, std::size_t at) {
    if (at >= text.size()) return 0;
    const auto c = static_cast<unsigned char>(text[at]);
    std::size_t n = 1;
    if ((c & 0xe0) == 0xc0) n = 2;
    else if ((c & 0xf0) == 0xe0) n = 3;
    else if ((c & 0xf8) == 0xf0) n = 4;
    if (at + n > text.size()) return 1;
    for (std::size_t i = 1; i < n; ++i) {
        if ((static_cast<unsigned char>(text[at + i]) & 0xc0) != 0x80) return 1;
    }
    return n;
}

bool ascii_space(char c) { return c == ' ' || (c >= '\t' && c <= '\r'); }

bool has_text(std::string_view text, std::size_t at) {
    while (at < text.size() && ascii_space(text[at])) ++at;
    return at < text.size();
}

struct Line {
    std::string_view text;
    bool ellipsis = false;
};

std::size_t fitting_prefix(ImFont* font, float size, std::string_view text, float max_width) {
    if (text.empty() || max_width <= 0.f) return 0;
    if (text_width(font, size, text) <= max_width) return text.size();
    std::size_t at = 0;
    std::size_t fitted = 0;
    while (at < text.size()) {
        const std::size_t next = at + utf8_next(text, at);
        if (next > text.size() || text_width(font, size, text.substr(0, next)) > max_width) break;
        at = next;
        fitted = next;
    }
    return fitted;
}

Line with_ellipsis(Line line, ImFont* font, float size, float max_width) {
    if (max_width <= 0.f) return {};
    const float dots_width = text_width(font, size, kEllipsis);
    if (dots_width > max_width) return {};
    const std::size_t fitted = fitting_prefix(font, size, line.text, max_width - dots_width);
    return {line.text.substr(0, fitted), true};
}

Line fit_line(std::string_view text, ImFont* font, float size, float max_width) {
    if (text.empty() || max_width <= 0.f) return {};
    if (text_width(font, size, text) <= max_width) return {text, false};
    return with_ellipsis({text, false}, font, size, max_width);
}

std::vector<Line> wrap_lines(std::string_view text, ImFont* font, float size, float max_width, int max_lines) {
    std::vector<Line> lines;
    if (text.empty() || max_width <= 0.f || max_lines <= 0) return lines;
    std::size_t pos = 0;
    while (has_text(text, pos) && lines.size() < static_cast<std::size_t>(max_lines)) {
        while (pos < text.size() && ascii_space(text[pos])) ++pos;
        if (pos >= text.size()) break;
        const std::size_t line_begin = pos;
        std::size_t line_end = line_begin;
        std::size_t cursor = pos;
        while (cursor < text.size()) {
            const std::size_t word_begin = cursor;
            std::size_t word_end = word_begin;
            while (word_end < text.size() && !ascii_space(text[word_end])) ++word_end;
            if (word_end == word_begin) break;
            const std::string_view candidate = text.substr(line_begin, word_end - line_begin);
            if (text_width(font, size, candidate) <= max_width) {
                line_end = word_end;
                cursor = word_end;
                while (cursor < text.size() && ascii_space(text[cursor])) ++cursor;
                pos = cursor;
                continue;
            }
            if (line_end > line_begin) {
                pos = word_begin;
                break;
            }
            const std::string_view word = text.substr(word_begin, word_end - word_begin);
            std::size_t prefix = fitting_prefix(font, size, word, max_width);
            if (prefix == 0) prefix = utf8_next(word, 0);
            line_end = word_begin + prefix;
            pos = line_end;
            break;
        }
        if (line_end == line_begin) {
            line_end = line_begin + utf8_next(text, line_begin);
            pos = line_end;
        }
        lines.push_back({text.substr(line_begin, line_end - line_begin), false});
    }
    return lines;
}

float wrapped_height(const std::vector<Line>& lines, float size) {
    return lines.empty() ? 0.f : static_cast<float>(lines.size()) * line_height(size);
}

void draw_line_parts(ImDrawList* draw, ImFont* font, float size, float x, float cy, bool right, ImU32 color, Line line) {
    if (line.text.empty() && !line.ellipsis) return;
    const float prefix_width = (right || line.ellipsis) ? text_width(font, size, line.text) : 0.f;
    const float dots_width = line.ellipsis ? text_width(font, size, kEllipsis) : 0.f;
    const float draw_x = right ? x - prefix_width - dots_width : x;
    const float y = cy - font_height(font, size) * 0.5f;
    if (!line.text.empty()) {
        draw->AddText(font, size, {draw_x, y}, color, line.text.data(), line.text.data() + line.text.size());
    }
    if (line.ellipsis) draw->AddText(font, size, {draw_x + prefix_width, y}, color, kEllipsis);
}

void draw_ellipsized(ImDrawList* draw, ImFont* font, float size, float x, float cy, float max_width, bool right,
                     ImU32 color, std::string_view text) {
    draw_line_parts(draw, font, size, x, cy, right, color, fit_line(text, font, size, max_width));
}

void draw_lines(ImDrawList* draw, ImFont* font, float size, float x, float top, const std::vector<Line>& lines, ImU32 color) {
    const float height = line_height(size);
    for (std::size_t i = 0; i < lines.size(); ++i) {
        const float cy = top + (static_cast<float>(i) + 0.5f) * height;
        draw_line_parts(draw, font, size, x, cy, false, color, lines[i]);
    }
}

// Java's painter puts every letter a whole number of pixels after the last.
void draw_whole_steps(ImDrawList* draw, ImFont* font, float size, float x, float cy, float end, ImU32 color, std::string_view text) {
    const float y = std::round(cy - font_height(font, size) * 0.5f);
    for (std::size_t at = 0; at < text.size();) {
        const std::string_view letter = text.substr(at, utf8_next(text, at));
        const float step = std::floor(text_width(font, size, letter) + 0.5f);
        if (x + step > end) return;
        draw->AddText(font, size, {x, y}, color, letter.data(), letter.data() + letter.size());
        x += step;
        at += letter.size();
    }
}

std::string ascii_upper(std::string_view text) {
    std::string out(text);
    for (char& c : out) {
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
    }
    return out;
}

std::string_view first_character(std::string_view text) {
    if (text.empty()) return {};
    return text.substr(0, utf8_next(text, 0));
}

bool blank(std::string_view text) {
    for (char c : text) {
        if (!ascii_space(c)) return false;
    }
    return true;
}

float badge_width(ImFont* font, float size, std::string_view text) {
    return text.empty() ? 0.f : text_width(font, size, text) + points(16.f);
}

void draw_badge(ImDrawList* draw, ImFont* font, float size, float x, float cy, std::string_view text,
                const Palette& palette) {
    if (text.empty()) return;
    const float width = badge_width(font, size, text);
    const float height = points(18.f);
    draw->AddRectFilled({x, cy - height * 0.5f}, {x + width, cy + height * 0.5f}, u32(palette.badge), height * 0.5f);
    draw_line_parts(draw, font, size, x + points(8.f), cy, false, u32(palette.dim), {text, false});
}

struct Item {
    ImGuiID id = 0;
    ImVec2 min{};
    ImVec2 max{};
    bool pressed = false;
    bool hovered = false;
    bool active = false;
    bool visible = false;
};

Item invisible_item(const char* id, ImVec2 size) {
    const ImGuiID expected = ImGui::GetID(id);
    const bool pressed = ImGui::InvisibleButton(id, size, ImGuiButtonFlags_EnableNav);
    Item item;
    item.id = expected;
    item.min = ImGui::GetItemRectMin();
    item.max = ImGui::GetItemRectMax();
    item.pressed = pressed;
    const bool current = expected != 0 && ImGui::GetItemID() == expected;
    item.hovered = current && ImGui::IsItemHovered();
    item.active = current && ImGui::IsItemActive();
    item.visible = current && ImGui::IsItemVisible();
    return item;
}

CardUse use_of(const Item& item) {
    const ImGuiIO& io = ImGui::GetIO();
    CardUse use;
    use.clicked = item.pressed && !(ImGui::IsMouseReleased(0) && io.MouseClickedLastCount[0] >= 2);
    use.opened = item.hovered && ImGui::IsMouseDoubleClicked(0);
    use.menu = item.hovered && ImGui::IsMouseReleased(ImGuiMouseButton_Right);
    return use;
}

struct Motion {
    float hover = 0.f;
    float press = 0.f;
    float selected = 0.f;
};

Motion motion_of(const char* id, const Item& item, bool selected) {
    const float hover = item.hovered ? 1.f : 0.f;
    const float press = item.active ? 1.f : 0.f;
    const float selection = selected ? 1.f : 0.f;
    ImGui::PushID(id);
    Motion motion;
    motion.hover = eased(ImGui::GetID("hover"), hover, hover, 18.f);
    motion.press = eased(ImGui::GetID("press"), press, press, 26.f);
    motion.selected = eased(ImGui::GetID("selected"), selection, selection, 14.f);
    ImGui::PopID();
    return motion;
}

void focus_of(const Item& item, float rounding) {
    // InvisibleButton draws this too; redraw it above the custom card surface.
    ImGui::RenderNavCursor(ImRect(item.min, item.max), item.id, ImGuiNavRenderCursorFlags_None, rounding);
}

}  // namespace

CardUse card(const char* id, ImVec2 size, const CardText& text, bool selected) {
    const Item item = invisible_item(id, size);
    const CardUse use = use_of(item);
    if (!item.visible) return use;
    const Motion motion = motion_of(id, item, selected);
    const Palette palette = capture_palette();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const float width = item.max.x - item.min.x;
    const float lift = points(2.f) * motion.hover - points(1.5f) * motion.press;
    const ImVec2 min{item.min.x, item.min.y - lift};
    const ImVec2 max{item.max.x, item.max.y - lift};
    const float radius = points(8.f);
    if (motion.hover > 0.01f) {
        for (int i = 2; i >= 0; --i) {
            const float f = static_cast<float>(i);
            const float spread = points(2.f + f * 2.f);
            const float dy = points(3.f + f * 2.f);
            const ImVec4 shadow{0.f, 0.f, 0.f, 0.07f * motion.hover / (f + 1.f)};
            draw->AddRectFilled({min.x - spread + points(1.f), min.y + dy},
                                {max.x + spread - points(1.f), max.y + dy}, u32(shadow), radius + spread);
        }
    }
    ImVec4 fill = mix(palette.surface, palette.surface_hover, motion.hover);
    if (motion.press > 0.f) fill = shade(fill, -0.05f * motion.press);
    draw->AddRectFilled(min, max, u32(fill), radius);
    draw->AddRect(min, max, u32(mix(palette.border, palette.strong, motion.selected)), radius, points(1.f));

    draw->PushClipRect(min, max, true);
    const float pad = points(14.f);
    const float content_x = min.x + pad;
    const float content_width = std::max(0.f, width - pad * 2.f);
    const float badge_size = letters(11.f);
    const float badge_w = badge_width(medium_font(), badge_size, view(text.badge));
    const float title_width = std::max(0.f, content_width - (badge_w > 0.f ? badge_w + points(8.f) : 0.f));
    const float title_size = letters(14.f);
    const std::vector<Line> title = wrap_lines(view(text.title), bold_font(), title_size, title_width, 2);
    float ty = min.y + pad;
    draw_lines(draw, bold_font(), title_size, content_x, ty, title, u32(palette.text));
    ty += wrapped_height(title, title_size);
    if (!text.text.empty()) {
        ty += points(4.f);
        const float description_size = letters(12.f);
        const std::vector<Line> description = wrap_lines(view(text.text), ImGui::GetFont(), description_size, content_width, 2);
        draw_lines(draw, ImGui::GetFont(), description_size, content_x, ty, description, u32(palette.dim));
    }
    if (!text.note.empty()) {
        draw_ellipsized(draw, ImGui::GetFont(), letters(11.f), content_x, max.y - pad - points(2.f), content_width, false,
                        u32(palette.faint), view(text.note));
    }
    draw->PopClipRect();
    if (text.faded) draw->AddRectFilled(min, max, u32(with_alpha(palette.background, 0.55f)), radius);
    if (!text.badge.empty()) {
        draw_badge(draw, medium_font(), badge_size, max.x - points(10.f) - badge_w, min.y + points(19.f), view(text.badge), palette);
    }
    focus_of(item, radius);
    return use;
}

CardUse list_row(const char* id, ImVec2 size, const CardText& text, bool selected) {
    const Item item = invisible_item(id, size);
    const CardUse use = use_of(item);
    if (!item.visible) return use;
    const Motion motion = motion_of(id, item, selected);
    const Palette palette = capture_palette();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const float height = item.max.y - item.min.y;
    const float radius = points(6.f);
    ImVec4 fill = mix(palette.surface, palette.surface_hover, motion.hover);
    if (motion.press > 0.f) fill = shade(fill, -0.05f * motion.press);
    draw->AddRectFilled(item.min, item.max, u32(fill), radius);
    draw->AddRect(item.min, item.max, u32(mix(palette.border, palette.strong, motion.selected)), radius, points(1.f));

    draw->PushClipRect(item.min, item.max, true);
    const float bar_height = std::max(0.f, height - points(16.f));
    if (motion.selected > 0.01f && bar_height > 0.f) {
        const float y = item.min.y + (height - bar_height) * 0.5f;
        draw->AddRectFilled({item.min.x + points(4.f), y}, {item.min.x + points(7.f), y + bar_height},
                            u32(with_alpha(palette.accent, motion.selected)), points(1.5f));
    }
    const float pad = points(14.f);
    const float content_x = item.min.x + pad;
    const float right = item.max.x - pad;
    const float cy = item.min.y + height * 0.5f;
    const float note_size = letters(12.f);
    const float note_width = text_width(ImGui::GetFont(), note_size, view(text.note));
    if (!text.note.empty()) {
        draw_ellipsized(draw, ImGui::GetFont(), note_size, right, cy, std::max(0.f, right - content_x), true, u32(palette.dim), view(text.note));
    }
    const float left_width = std::max(0.f, right - content_x - (text.note.empty() ? 0.f : note_width + points(16.f)));
    const float title_size = letters(14.f);
    if (!text.text.empty()) {
        draw_ellipsized(draw, bold_font(), title_size, content_x, item.min.y + height * 0.36f, left_width, false,
                        u32(palette.text), view(text.title));
        draw_ellipsized(draw, ImGui::GetFont(), letters(12.f), content_x, item.min.y + height * 0.68f, left_width, false,
                        u32(palette.faint), view(text.text));
    } else {
        draw_ellipsized(draw, bold_font(), title_size, content_x, cy, left_width, false, u32(palette.text), view(text.title));
    }
    draw->PopClipRect();
    if (text.faded) draw->AddRectFilled(item.min, item.max, u32(with_alpha(palette.background, 0.55f)), radius);
    focus_of(item, radius);
    return use;
}

bool foldout(const char* title, bool& open) {
    const Item item = invisible_item(title, {std::max(1.f, ImGui::GetContentRegionAvail().x), points(26.f)});
    if (item.pressed) open = !open;
    if (!item.visible) return open;
    const Motion motion = motion_of(title, item, false);
    ImGui::PushID(title);
    const float turned = eased(ImGui::GetID("open"), open ? 1.f : 0.f, open ? 1.f : 0.f);
    ImGui::PopID();
    const Palette palette = capture_palette();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    ImVec4 fill = mix(with_alpha(palette.surface, 0.9f), palette.surface_hover, motion.hover);
    if (motion.press > 0.f) fill = shade(fill, -0.05f * motion.press);
    const float bottom = item.max.y - points(2.f), cy = (item.min.y + bottom) * 0.5f;
    draw->AddRectFilled(item.min, {item.max.x, bottom}, quiet(fill), points(5.f));

    // ">" that turns to point down.
    const float angle = turned * 1.5707963f, c = std::cos(angle), s = std::sin(angle);
    const auto at = [&](float x, float y) {
        return ImVec2{item.min.x + points(13.f + x * c - y * s), cy + points(x * s + y * c)};
    };
    const ImVec2 chevron[]{at(-3.f, -4.f), at(3.f, 0.f), at(-3.f, 4.f)};
    draw->AddPolyline(chevron, 3, u32(mix(palette.dim, palette.text, std::max(motion.hover, turned * 0.5f))), ImDrawFlags_None, points(1.6f));
    draw_ellipsized(draw, bold_font(), letters(13.f), item.min.x + points(26.f), cy, item.max.x - item.min.x - points(26.f), false,
                    u32(palette.text), title);
    draw->AddRectFilled({item.min.x, item.max.y - points(1.f)}, item.max, quiet(palette.separator));
    focus_of(item, points(5.f));
    return open;
}

bool nav_row(const char* label, bool selected, float at_height) {
    const float width = ImGui::GetContentRegionAvail().x;
    const Item item = invisible_item(label, {width, points(at_height)});
    const CardUse use = use_of(item);
    if (!item.visible) return use.clicked;
    const Motion motion = motion_of(label, item, selected);
    const Palette palette = capture_palette();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const float height = item.max.y - item.min.y;
    const float active = std::max(motion.hover * 0.65f, motion.selected);
    if (active > 0.01f) {
        const float alpha = 0.55f * motion.hover + 0.5f * motion.selected - 0.1f * motion.press;
        draw->AddRectFilled(item.min, item.max, quiet(with_alpha(palette.surface_hover, alpha)), points(6.f));
    }
    const float bar_height = (height - points(14.f)) * active;
    if (bar_height > points(0.5f)) {
        const float y = item.min.y + (height - bar_height) * 0.5f;
        draw->AddRectFilled({item.min.x + points(4.f), y}, {item.min.x + points(7.f), y + bar_height},
                            u32(with_alpha(palette.accent, std::min(1.f, 0.5f + 0.5f * motion.selected))), points(1.5f));
    }
    std::string_view shown(label);
    if (const std::size_t hash = shown.find("##"); hash != std::string_view::npos) shown = shown.substr(0, hash);
    ImFont* font = motion.selected > 0.5f ? bold_font() : ImGui::GetFont();
    draw_whole_steps(draw, font, letters(14.f), item.min.x + points(16.f), item.min.y + height * 0.5f, item.max.x - points(16.f),
                     u32(mix(palette.dim, palette.text, active)), shown);
    focus_of(item, points(6.f));
    return use.clicked;
}

bool value_row(const char* id, const std::string& value, const char* action) {
    const float width = ImGui::GetContentRegionAvail().x;
    const Item item = invisible_item(id, {width, points(38.f)});
    const CardUse use = use_of(item);
    if (!item.visible) return use.clicked;
    const Motion motion = motion_of(id, item, false);
    const Palette palette = capture_palette();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const float height = item.max.y - item.min.y;
    if (motion.hover > 0.01f) {
        draw->AddRectFilled(item.min, item.max, quiet(with_alpha(palette.surface_hover, 0.55f * motion.hover)), points(6.f));
    }
    const float inset = points(16.f);
    const float action_size = letters(11.f);
    const std::string_view action_text(action);
    const float action_width = text_width(medium_font(), action_size, action_text);
    const float action_x = item.max.x - inset - action_width;
    const float value_width = std::max(0.f, action_x - points(8.f) - (item.min.x + inset));
    std::string_view shown = view(value);
    if (blank(value)) shown = "(not set)";
    draw->PushClipRect(item.min, item.max, true);
    draw_ellipsized(draw, ImGui::GetFont(), letters(12.f), item.min.x + inset, item.min.y + height * 0.5f, value_width, false, u32(palette.dim), shown);
    if (!action_text.empty()) {
        draw_line_parts(draw, medium_font(), action_size, action_x, item.min.y + height * 0.5f, false,
                        quiet(mix(palette.faint, palette.accent, motion.hover)), {action_text, false});
    }
    draw->PopClipRect();
    focus_of(item, points(6.f));
    return use.clicked;
}

void rule() {
    const float width = ImGui::GetContentRegionAvail().x, height = points(8.f);
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::Dummy({width, height});
    const Palette palette = capture_palette();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const float tick = at.x + std::min(points(16.f), width), cy = at.y + height * 0.5f;
    hairline(draw, at.x, tick, cy, palette.accent);
    hairline(draw, tick, at.x + width, cy, palette.separator);
}

void push_letters(float size, bool medium) {
    ImGui::PushFont(medium ? medium_font() : nullptr, ImGui::GetStyle().FontSizeBase * size * kFontHeight / 16.f);
}

void small_heading(const char* title) {
    const float width = ImGui::GetContentRegionAvail().x;
    const float height = points(18.f);
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::Dummy({width, height});
    if (!ImGui::IsRectVisible(at, {at.x + width, at.y + height})) return;
    const std::string label = ascii_upper(title);
    ImFont* font = medium_font();
    const float size = letters(11.f);
    const float label_width = text_width(font, size, label);
    const float cy = at.y + height * 0.5f;
    const Palette palette = capture_palette();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw_line_parts(draw, font, size, at.x, cy, false, u32(palette.dim), {std::string_view(label), false});
    const float line_x = at.x + label_width + points(10.f);
    if (line_x < at.x + width) {
        hairline(draw, line_x, at.x + width, cy, palette.separator);
    }
}

void hero(const std::string& name, const std::string& badge) {
    const float width = ImGui::GetContentRegionAvail().x;
    if (width < 1.f) return;
    ImFont* medium = medium_font();
    const float thumbnail_height = points(120.f);
    const float gap = points(12.f);
    const float name_size = letters(16.f);
    const float badge_size = letters(11.f);
    const float badge_height = points(18.f);
    const std::vector<Line> name_lines = wrap_lines(view(name), medium, name_size, width, 2);
    const float name_height = wrapped_height(name_lines, name_size);
    const float name_top = thumbnail_height + gap;
    float used = thumbnail_height;
    if (!name.empty()) used = name_top + name_height;
    float badge_cy = 0.f;
    if (!badge.empty()) {
        const float badge_top = (name.empty() ? thumbnail_height : used) + gap;
        badge_cy = badge_top + badge_height * 0.5f;
        used = badge_top + badge_height;
    }
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::Dummy({width, used});
    if (!ImGui::IsRectVisible(at, {at.x + width, at.y + used})) return;
    const Palette palette = capture_palette();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->PushClipRect(at, {at.x + width, at.y + used}, true);
    const ImVec2 panel_max{at.x + width, at.y + thumbnail_height};
    draw->AddRectFilled(at, panel_max, u32(palette.surface_hover), points(8.f));
    draw->AddRect(at, panel_max, u32(palette.border), points(8.f), points(1.f));
    std::string monogram = name.empty() ? "?" : ascii_upper(first_character(view(name)));
    if (monogram.empty()) monogram = "?";
    const float letter_size = letters(48.f);
    const float letter_width = text_width(medium, letter_size, monogram);
    const float letter_height = font_height(medium, letter_size);
    draw->AddText(medium, letter_size,
                  {at.x + (width - letter_width) * 0.5f, at.y + (thumbnail_height - letter_height) * 0.5f},
                  u32(with_alpha(palette.text, 0.18f)), monogram.data(), monogram.data() + monogram.size());
    draw_lines(draw, medium, name_size, at.x, at.y + name_top, name_lines, u32(palette.text));
    if (!badge.empty()) draw_badge(draw, medium, badge_size, at.x, at.y + badge_cy, view(badge), palette);
    draw->PopClipRect();
}

}  // namespace mason::editor
