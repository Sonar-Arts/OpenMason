#include "app/asset/strip.hpp"

#include "app/cards.hpp"
#include "app/painted_text.hpp"
#include "app/ui.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>

namespace mason::editor::assetui {

namespace {

float clamped(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
Argb byte_of(float v) { return static_cast<Argb>(std::floor(clamped(v) * 255.f + 0.5f)); }
int part_of(Argb c, int shift) { return static_cast<int>(c >> shift & 0xFF); }
Argb put_together(int a, int r, int g, int b) {
    return static_cast<Argb>(a) << 24 | static_cast<Argb>(r) << 16 | static_cast<Argb>(g) << 8 | static_cast<Argb>(b);
}
Argb argb(const ImVec4& c) { return byte_of(c.w) << 24 | byte_of(c.x) << 16 | byte_of(c.y) << 8 | byte_of(c.z); }

double luminance(Argb c) {
    const auto linear = [](int channel) {
        const double v = channel / 255.0;
        return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * linear(part_of(c, 16)) + 0.7152 * linear(part_of(c, 8)) + 0.0722 * linear(part_of(c, 0));
}
double contrast(Argb a, Argb b) {
    const double la = luminance(a), lb = luminance(b);
    return (std::max(la, lb) + 0.05) / (std::min(la, lb) + 0.05);
}

ImFont* font_of(Weight w) { return w == Weight::regular ? ImGui::GetFont() : w == Weight::medium ? medium_font() : bold_font(); }
constexpr float kAscent = 1.02f, kDescent = 0.3f;  // of the font, for letters of size 1
float half_steps(float size) { return std::round(size * 2) / 2; }

// Java's painter puts every letter a whole number of points after the last.
float step(ImFont* font, std::string_view letter, float size) { return std::floor(text_width(font, size * kFontHeight, letter) + 0.5f); }

float width_of(ImFont* font, std::string_view s, float size) {
    float width = 0;
    for (std::size_t at = 0; at < s.size();) {
        const std::string_view letter = s.substr(at, utf8_next(s, at));
        width += step(font, letter, size);
        at += letter.size();
    }
    return width;
}

// 0 to 1, as the numbers are, not as light.
float luminance_shown(Argb c) {
    return (0.2126f * static_cast<float>(part_of(c, 16)) + 0.7152f * static_cast<float>(part_of(c, 8)) + 0.0722f * static_cast<float>(part_of(c, 0))) / 255.f;
}

struct Press {
    std::string strip, part;
    bool right = false;
};
std::optional<Press> g_press;

}  // namespace

Argb mix(Argb from, Argb to, float t) {
    t = clamped(t);
    const auto between = [&](int shift) {
        const int a = part_of(from, shift), b = part_of(to, shift);
        return static_cast<int>(static_cast<float>(a) + static_cast<float>(b - a) * t) & 0xFF;
    };
    return put_together(between(24), between(16), between(8), between(0));
}

Argb shade(Argb c, float by) {
    const float f = clamped(std::abs(by));
    const auto shaded = [&](int shift) {
        const auto v = static_cast<float>(part_of(c, shift));
        return static_cast<int>(by >= 0 ? v + static_cast<float>(255 - part_of(c, shift)) * f : v * (1.f - f));
    };
    return put_together(part_of(c, 24), shaded(16), shaded(8), shaded(0));
}

Argb alpha(Argb c, float a) { return byte_of(a) << 24 | (c & 0x00FFFFFF); }

Argb readable_on(Argb background) {
    constexpr Argb kLight = 0xFFFFFFFF, kDark = 0xFF15171B;
    return contrast(background, kLight) >= contrast(background, kDark) ? kLight : kDark;
}

StripTheme StripTheme::now() {
    const ImVec4* const c = ImGui::GetStyle().Colors;
    StripTheme t{};
    t.surface = argb(c[ImGuiCol_FrameBg]);
    t.hover = argb(c[ImGuiCol_FrameBgHovered]);
    t.accent = alpha(argb(c[ImGuiCol_HeaderActive]), 1);
    t.accent_hover = shade(t.accent, 0.12f);
    t.on_accent = readable_on(t.accent);
    t.text = argb(c[ImGuiCol_Text]);
    t.dim = argb(c[ImGuiCol_TextDisabled]);
    t.faint = alpha(t.text, 0.35f);
    t.border = c[ImGuiCol_Border].w < 0.04f ? alpha(shade(t.surface, 0.25f), 0.5f) : argb(c[ImGuiCol_Border]);
    t.strong = alpha(t.accent, 0.85f);
    t.separator = argb(c[ImGuiCol_Separator]);
    t.badge = shade(t.surface, 0.10f);
    t.error = argb(tone(Tone::error));
    t.danger = argb(tone(Tone::danger));
    return t;
}

// --- Painting ---

// Java paints into a picture whose colours are multiplied by their alpha, and ImGui lays that over the window as if they were not. With P and A in the
// picture already, a colour c of alpha a makes a pixel of alpha T = A + a - A a, which ends as (c a + P (1 - a)) T over what is below. Drawn on the window
// itself, c has to be c T + P (1 - a) (1 - A) for that.
ImU32 Painter::ink(Argb c, float x, float y, float w, float h, bool covers) {
    const float a = static_cast<float>(part_of(c, 24)) / 255.f, cx = x + w / 2, cy = y + h / 2;
    const auto it = std::ranges::find_if(filled_.rbegin(), filled_.rend(), [&](const Filled& f) { return cx >= f.x && cy >= f.y && cx <= f.right && cy <= f.bottom; });
    const Filled under = it == filled_.rend() ? Filled{} : *it;
    const float both = under.alpha + a - under.alpha * a;
    Filled now{x, y, x + w, y + h, {}, both};
    float shown[3]{};
    for (std::size_t i = 0; i < 3; ++i) {
        const float v = static_cast<float>(part_of(c, 16 - static_cast<int>(i) * 8)) / 255.f, below = under.color[i];
        shown[i] = v * both + below * (1 - a) * (1 - under.alpha);
        now.color[i] = v * a + below * (1 - a);
    }
    if (covers) filled_.push_back(now);
    return ImGui::GetColorU32(ImVec4(shown[0], shown[1], shown[2], a));
}

void Painter::fill(float x, float y, float w, float h, Argb c) { round(x, y, w, h, 0, c); }

void Painter::round(float x, float y, float w, float h, float radius, Argb c) {
    if (w <= 0 || h <= 0) return;
    draw_->AddRectFilled(at(x, y), at(x + w, y + h), ink(c, x, y, w, h, true), std::min({radius, w / 2, h / 2}) * scale_);
}

void Painter::outline(float x, float y, float w, float h, float radius, float width, Argb c) {
    if (w <= width || h <= width) return;
    // The line lies inside. ImGui sets it in by half a pixel itself.
    const float in = (width * scale_ - 1) / 2;
    const ImVec2 from = at(x, y), to = at(x + w, y + h);
    draw_->AddRect({from.x + in, from.y + in}, {to.x - in, to.y - in}, ink(c, x, y, w, h), std::min({radius, (w - width) / 2, (h - width) / 2}) * scale_, width * scale_);
}

void Painter::text(std::string_view s, float x, float cy, Align align, Weight weight, float size, Argb c) {
    size = half_steps(size);
    ImFont* const font = font_of(weight);
    const float width = width_of(font, s, size);
    if (align != Align::left) x -= align == Align::center ? width / 2 : width;
    const float line = size * kFontHeight * scale_;
    // Skia sets the line on whole pixels, below the middle by half of what letters are higher above it than below. ImGui wants its upper edge.
    const float y = std::round(at(0, cy).y + (kAscent - kDescent) / 2 * size * scale_) - font->GetFontBaked(line)->Ascent;
    const ImU32 color = ink(c, x, cy, width, 0);
    // Skia makes the edges of light letters stronger. What is drawn a second time, faintly, comes close: the edges gain, the inside has all already.
    const float more = std::clamp(luminance_shown(c) - 0.4f, 0.f, 0.6f);
    const ImU32 again = part_of(c, 24) == 255 && more > 0.02f ? (color & ~IM_COL32_A_MASK) | static_cast<ImU32>(more * 255.f) << IM_COL32_A_SHIFT : 0;
    for (std::size_t i = 0; i < s.size();) {
        const std::string_view letter = s.substr(i, utf8_next(s, i));
        const ImVec2 where{std::round(at(x, 0).x), y};
        draw_->AddText(font, line, where, color, letter.data(), letter.data() + letter.size());
        if (again) draw_->AddText(font, line, where, again, letter.data(), letter.data() + letter.size());
        x += step(font, letter, size);
        i += letter.size();
    }
}

void Painter::fit(std::string_view s, float x, float cy, float max_width, Weight weight, float size, Argb c) {
    if (measure(s, weight, size) <= max_width) return text(s, x, cy, Align::left, weight, size, c);
    constexpr std::string_view kCut = "...";
    const float left = max_width - measure(kCut, weight, size);
    if (left < 0) return;
    std::size_t end = 0;
    for (std::size_t next = utf8_next(s, 0); next <= s.size() && measure(s.substr(0, next), weight, size) <= left; next += utf8_next(s, next)) {
        end = next;
        if (next == s.size()) break;
    }
    text(std::string(s.substr(0, end)).append(kCut), x, cy, Align::left, weight, size, c);
}

float Painter::measure(std::string_view s, Weight weight, float size) const { return width_of(font_of(weight), s, half_steps(size)); }

float Painter::badge_width(std::string_view s) const { return measure(s, Weight::medium, kCaption) + 16; }

float Painter::badge(float x, float cy, std::string_view s) {
    if (s.empty()) return 0;
    const float width = badge_width(s);
    round(x, cy - 9, width, 18, 9, theme.badge);
    text(s, x + 8, cy, Align::left, Weight::medium, kCaption, theme.dim);
    return width;
}

void Painter::image(ImTextureID picture, float x, float y, float w, float h) {
    const ImGuiPlatformIO& platform = ImGui::GetPlatformIO();
    if (platform.DrawCallback_SetSamplerNearest) draw_->AddCallback(platform.DrawCallback_SetSamplerNearest, nullptr);
    constexpr float kLess = 0.0005f;  // where a pixel lies between two of the picture, Skia takes the first
    draw_->AddImage(picture, at(x, y), at(x + w, y + h), {-kLess, -kLess}, {1 - kLess, 1 - kLess});
    if (platform.DrawCallback_SetSamplerLinear) draw_->AddCallback(platform.DrawCallback_SetSamplerLinear, nullptr);
}

// --- Parts ---

void Strip::add(std::string id, float x, float y, float w, float h, Paint paint, bool selected) {
    parts_.push_back({std::move(id), x, y, w, h, std::move(paint), selected});
}

float Strip::available() { return ImGui::GetContentRegionAvail().x / points(1); }

void Strip::press_next(std::string id, std::string part, bool right) { g_press = Press{std::move(id), std::move(part), right}; }

Strip::Open Strip::open(const char* id, float width, float height) {
    Open out;
    const float scale = points(1);
    const ImVec2 size{width * scale, height * scale};
    if (size.x < 1 || size.y < 1 || parts_.empty()) return out;
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton(id, size);
    const bool active = ImGui::IsItemActive();
    if (ImGui::IsItemHovered()) {
        const ImVec2 mouse{(ImGui::GetMousePos().x - origin.x) / scale, (ImGui::GetMousePos().y - origin.y) / scale};
        for (const Part& p : parts_) {
            if (mouse.x >= p.x && mouse.x <= p.x + p.w && mouse.y >= p.y && mouse.y <= p.y + p.h) out.use.hovered = p.id;
        }
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) out.use.clicked = out.use.hovered;
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) out.use.right = out.use.hovered;
    }
    if (g_press && g_press->strip == id && std::ranges::find(parts_, g_press->part, &Part::id) != parts_.end()) {
        out.use.hovered = g_press->part;
        (g_press->right ? out.use.right : out.use.clicked) = g_press->part;
        g_press.reset();
    }

    ImGui::PushID(id);
    ImGuiStorage& kept = *ImGui::GetStateStorage();
    const int frame = ImGui::GetFrameCount();
    for (const Part& p : parts_) {
        ImGui::PushID(p.id.c_str());
        const ImGuiID ids[]{ImGui::GetID("hover"), ImGui::GetID("press"), ImGui::GetID("selected")};
        int& seen = *kept.GetIntRef(ImGui::GetID("seen"), -2);
        if (std::exchange(seen, frame) < frame - 1) {  // a new one begins at rest
            for (const ImGuiID i : ids) kept.SetFloat(i, 0);
        }
        const bool hovered = p.id == out.use.hovered;
        out.eases.push_back({eased(ids[0], hovered ? 1.f : 0.f, 0, 18), eased(ids[1], hovered && active ? 1.f : 0.f, 0, 26), eased(ids[2], p.selected ? 1.f : 0.f, 0, 14)});
        ImGui::PopID();
    }
    ImGui::PopID();
    ImDrawList* const draw = ImGui::GetWindowDrawList();
    draw->PushClipRect(origin, {origin.x + size.x, origin.y + size.y}, true);
    out.painter.emplace(draw, origin, scale);
    return out;
}

void Strip::close(Open& open) {
    if (!open.painter) return;
    open.painter->draw_->PopClipRect();
    open.painter.reset();
}

Strip::Use Strip::draw(const char* id, float width, float height) {
    Open drawn = open(id, width, height);
    if (drawn.painter) {
        for (std::size_t i = 0; i < parts_.size(); ++i) {
            const Part& p = parts_[i];
            if (p.paint) p.paint(*drawn.painter, p.x, p.y, p.w, p.h, drawn.eases[i]);
        }
    }
    close(drawn);
    return drawn.use;
}

}  // namespace mason::editor::assetui
