#include "app/texture_color.hpp"

#include "app/cards.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>

namespace mason::editor {

using paint::Color;

namespace {

constexpr std::size_t kMostRecent = 10;
constexpr float kHueWidth = 18, kHueGap = 8, kAlphaHeight = 14, kSmallestSquare = 120, kLargestSquare = 280;
constexpr float kSliderWidth = 200, kSliderHeight = 28;
constexpr float kRecentSize = 22, kPaletteSize = 24, kBetweenColors = 3;
constexpr ImU32 kEdge = 0xFF666666;

int percent(int alpha) { return static_cast<int>(static_cast<float>(alpha) / 255.0f * 100); }
ImVec2 square_of(ImVec2 at, float side) { return {at.x + side, at.y + side}; }

// The last item is held: how far along it the mouse is, from 0 to 1.
std::optional<ImVec2> held_at() {
    if (!ImGui::IsItemActive() || !(ImGui::IsMouseDragging(0, 0) || ImGui::IsMouseClicked(0))) return std::nullopt;
    const ImVec2 from = ImGui::GetItemRectMin(), size = ImGui::GetItemRectSize(), mouse = ImGui::GetMousePos();
    return ImVec2(std::clamp(mouse.x - from.x, 0.f, size.x) / size.x, std::clamp(mouse.y - from.y, 0.f, size.y) / size.y);
}
float wheel_on_item() { return ImGui::IsItemHovered() ? ImGui::GetIO().MouseWheel : 0.f; }

void checkerboard(ImVec2 at, float side) {
    ImDrawList* const list = ImGui::GetWindowDrawList();
    const float cell = points(8);
    const int cells = static_cast<int>(std::ceil(side / cell));
    for (int y = 0; y < cells; ++y) {
        for (int x = 0; x < cells; ++x) {
            const ImVec2 a{at.x + static_cast<float>(x) * cell, at.y + static_cast<float>(y) * cell};
            list->AddRectFilled(a, {std::min(a.x + cell, at.x + side), std::min(a.y + cell, at.y + side)}, (x + y) % 2 == 0 ? 0xFFCCCCCC : 0xFF999999);
        }
    }
}

// True when it was pressed.
bool swatch(const char* id, Color c, float side) {
    const ImVec2 at = ImGui::GetCursorScreenPos();
    checkerboard(at, side);
    ImGui::GetWindowDrawList()->AddRectFilled(at, square_of(at, side), c);
    ImGui::GetWindowDrawList()->AddRect(at, square_of(at, side), kEdge, 0, points(2));
    ImGui::InvisibleButton(id, {side, side});
    const bool pressed = ImGui::IsItemClicked(0);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("#%s\nAlpha: %d (%d%%)", paint::to_hex(c).c_str(), paint::alpha(c), percent(paint::alpha(c)));
    return pressed;
}

// Side by side, as many as there is room for. Call it before each.
class Rows {
public:
    explicit Rows(float side) : each_(std::max(1, static_cast<int>((ImGui::GetContentRegionAvail().x + points(kBetweenColors)) / (side + points(kBetweenColors))))) {}
    void next() {
        if (count_++ % each_ != 0) ImGui::SameLine(0, points(kBetweenColors));
    }

private:
    int each_, count_ = 0;
};

// ---- What Java paints with Skia

using Paint = SmallPicture::Paint;
using Shape = SmallPicture::Shape;

void edge(SmallPicture& p, const Shape& s) { p.stroke(s, 1.5f, kEdge); }

void mark(SmallPicture& p, const Shape& s) {
    p.stroke(s, 3, 0xFF000000);
    p.stroke(s, 1.5f, 0xFFFFFFFF);
}

void paint_square(SmallPicture& p, float side, const paint::Hsv& c) {
    const Shape all{0, 0, side, side, 4};
    p.fill(all, paint::from_hsv({c.h, 1, 1}, 255));
    p.fill(all, [side](float x, float) { return Paint{1, 1, 1, 1} * (1 - x / side); });
    p.fill(all, [side](float, float y) { return Paint{0, 0, 0, 1} * (y / side); });
    edge(p, all);
    const float x = c.s * side, y = (1 - c.v) * side;
    p.fill(Shape::circle(x, y, 9), 0x40FFFFFF);
    mark(p, Shape::circle(x, y, 6));
}

// Where a mark of six pixels begins so that it stays inside.
float mark_from(float at, float length) { return std::clamp(at - 3, 0.f, length - 6); }

void paint_hue(SmallPicture& p, float height, float hue) {
    const Shape all{0, 0, kHueWidth, height, 3};
    p.fill(all, [height](float, float y) {
        static constexpr std::array<Paint, 7> kStops{{{1, 0, 0, 1}, {1, 1, 0, 1}, {0, 1, 0, 1}, {0, 1, 1, 1}, {0, 0, 1, 1}, {1, 0, 1, 1}, {1, 0, 0, 1}}};
        const float at = std::clamp(y / height, 0.f, 1.f) * 6;
        const std::size_t i = std::min<std::size_t>(static_cast<std::size_t>(at), 5);
        const float t = at - static_cast<float>(i);
        const Paint &a = kStops[i], &b = kStops[i + 1];
        return Paint{a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, 1};
    });
    edge(p, all);
    const float y = mark_from(hue / 360 * height, height);
    mark(p, {2, y, kHueWidth - 2, y + 6, 3});
}

void paint_alpha(SmallPicture& p, float width, Color c) {
    const Shape all{0, 0, width, kAlphaHeight, 3};
    p.fill(all, [](float x, float y) {
        const int cell = static_cast<int>(x / (kAlphaHeight / 2)) + static_cast<int>(y / (kAlphaHeight / 2));
        return Paint::of(cell % 2 == 0 ? 0xFFCCCCCC : 0xFF999999);
    });
    p.fill(all, [width, opaque = Paint::of(c | paint::kBlack)](float x, float) { return opaque * (x / width); });
    edge(p, all);
    const float x = mark_from(static_cast<float>(paint::alpha(c)) / 255 * width, width);
    mark(p, {x, 2, x + 6, kAlphaHeight - 2, 3});
}

// The picture as an item, at the size it has at the standard one.
void show(SmallPicture& p, const char* id, float width, float height) {
    const ImVec2 at = ImGui::GetCursorScreenPos(), size{points(width), points(height)};
    ImGui::GetWindowDrawList()->AddImage(p.texture(), at, {at.x + size.x, at.y + size.y});
    ImGui::InvisibleButton(id, size);
}

}  // namespace

ColorColumn::ColorColumn(Preferences& preferences)
    : preferences_(preferences), palettes_(paint::Palettes::read(preferences)), recent_(paint::read_colors(preferences.text(paint::pref::kColorHistory))) {
    if (recent_.size() > kMostRecent) recent_.resize(kMostRecent);
}

void ColorColumn::take(Color c) {
    hsv_ = paint::to_hsv(c);
    alpha_ = paint::alpha(c);
}

void ColorColumn::used(Color c) {
    if (const Color now = color(); now != last_used_) previous_ = std::exchange(last_used_, now);
    remember(c);
    preferences_.save();
}

void ColorColumn::remember(Color c) {
    std::erase(recent_, c);
    recent_.insert(recent_.begin(), c);
    if (recent_.size() > kMostRecent) recent_.resize(kMostRecent);
    preferences_.set(paint::pref::kColorHistory, paint::write_colors(recent_));
}

void ColorColumn::draw(paint::Painter& painter) {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});  // tooltips and menus sit this close here
    ImGui::BeginChild("##color_panel", {0, 0}, ImGuiChildFlags_None, ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::Indent(points(8));
    ImGui::Spacing();
    draw_head();
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();
    draw_kinds();
    ImGui::Spacing();
    const float room = ImGui::GetContentRegionAvail().x / points(1);
    float width = std::min(room, kLargestSquare + kHueGap + kHueWidth);
    if (sliders_) {
        draw_sliders();
    } else {
        const float side = std::clamp(room - kHueGap - kHueWidth, kSmallestSquare, kLargestSquare);
        width = side + kHueGap + kHueWidth;
        draw_square(side);
        ImGui::SameLine(0, points(kHueGap));
        draw_hue(side);
    }
    ImGui::Spacing();
    draw_alpha(width);
    ImGui::Spacing();
    ImGui::SeparatorText("Recent");
    draw_recent();
    ImGui::Spacing();
    ImGui::SeparatorText("Palette");
    draw_palette();
    ImGui::Spacing();
    ImGui::Unindent(points(8));
    ImGui::EndChild();
    ImGui::PopStyleVar();
    painter.color = color();
}

// ---- The colour

void ColorColumn::draw_head() {
    const float side = points(38);
    swatch("##current_swatch", color(), side);
    ImGui::SameLine(0, points(4));
    if (swatch("##previous_swatch", previous_, side)) {
        const Color before = std::exchange(previous_, color());
        take(before);
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Previous color \u2014 click to swap");
    ImGui::SameLine(0, points(14));
    ImGui::BeginGroup();
    draw_hex();
    ImGui::TextDisabled("A %3d (%3d%%)", alpha_, percent(alpha_));
    ImGui::EndGroup();
}

void ColorColumn::draw_hex() {
    if (const Color now = color(); now != hex_shows_ && !typing_hex_) {
        paint::to_hex(now).copy(hex_.data(), 8);
        hex_[8] = 0;
        hex_shows_ = now;
    }
    ImGui::TextUnformatted("Hex");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(points(120));
    if (ImGui::InputText("##hex", hex_.data(), hex_.size(), ImGuiInputTextFlags_CharsHexadecimal | ImGuiInputTextFlags_CharsUppercase)) {
        hex_shows_ = paint::from_hex(hex_.data());
        take(hex_shows_);
    }
    typing_hex_ = ImGui::IsItemActive();
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Format: RRGGBBAA (e.g., FF8800FF)");
}

void ColorColumn::draw_kinds() {
    const auto kind = [this](const char* label, bool sliders) {
        const bool on = sliders_ == sliders;
        ImVec4 accent = ImGui::GetStyleColorVec4(ImGuiCol_HeaderActive);
        for (const auto& [part, alpha] : {std::pair{ImGuiCol_Button, 1.0f}, {ImGuiCol_ButtonHovered, 0.85f}, {ImGuiCol_ButtonActive, 0.70f}}) {
            accent.w = alpha;
            if (on) ImGui::PushStyleColor(part, accent);
        }
        if (ImGui::Button(label, {points(60), 0})) sliders_ = sliders;
        if (on) ImGui::PopStyleColor(3);
    };
    kind("HSV", false);
    ImGui::SameLine(0, points(2));
    kind("RGB", true);
}

void ColorColumn::draw_square(float side) {
    if (square_.begin(side, side, points(1), {hsv_.h, hsv_.s, hsv_.v})) paint_square(square_, side, hsv_);
    show(square_, "##square", side, side);
    if (const auto at = held_at()) hsv_.s = at->x, hsv_.v = 1 - at->y;
}

void ColorColumn::draw_hue(float height) {
    if (hue_bar_.begin(kHueWidth, height, points(1), {hsv_.h})) paint_hue(hue_bar_, height, hsv_.h);
    show(hue_bar_, "##hue", kHueWidth, height);
    if (const float wheel = wheel_on_item(); wheel != 0) hsv_.h = std::clamp(hsv_.h - wheel * 6, 0.f, 360.f);
    else if (const auto at = held_at(); at && std::abs(at->y * 360 - hsv_.h) > 0.1f) hsv_.h = at->y * 360;
}

void ColorColumn::draw_alpha(float width) {
    if (alpha_bar_.begin(width, kAlphaHeight, points(1), {hsv_.h, hsv_.s, hsv_.v, static_cast<float>(alpha_)})) paint_alpha(alpha_bar_, width, color());
    show(alpha_bar_, "##alpha", width, kAlphaHeight);
    if (const float wheel = wheel_on_item(); wheel != 0) alpha_ = std::clamp(alpha_ + paint::java_round(wheel * 8), 0, 255);
    else if (const auto at = held_at()) alpha_ = paint::java_round(at->x * 255);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Alpha = %d (%d%%)", alpha_, percent(alpha_));
}

void ColorColumn::draw_sliders() {
    ImGui::TextUnformatted("Color");
    ImGui::Spacing();
    ImGui::Spacing();
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::GetWindowDrawList()->AddRectFilled({at.x - points(5), at.y - points(5)}, {at.x + points(kSliderWidth + 80), at.y + points((kSliderHeight + 15) * 3 + 20)},
                                              0x18FFFFFF, points(4));
    for (int channel = 0; channel < 3; ++channel) {
        if (channel > 0) ImGui::Spacing(), ImGui::Spacing();
        draw_channel(channel);
    }
}

void ColorColumn::draw_channel(int channel) {
    static constexpr const char* kNames[] = {"R", "G", "B"};
    static constexpr const char* kIds[] = {"##R_slider", "##G_slider", "##B_slider"};
    const Color now = color();
    const int shift = channel * 8, value = static_cast<int>(now >> shift & 0xFF);
    const auto with = [&](int v) { return (now & ~(0xFFu << shift)) | static_cast<Color>(v) << shift; };
    const auto gap = [](float width) {
        ImGui::SameLine();
        ImGui::Dummy({points(width), 0});
        ImGui::SameLine();
    };
    ImGui::Text("%s:", kNames[channel]);
    gap(5);
    ImGui::TextDisabled("%3d", value);
    gap(10);

    const ImVec2 at = ImGui::GetCursorScreenPos(), size{points(kSliderWidth), points(kSliderHeight)}, end{at.x + size.x, at.y + size.y};
    ImDrawList* const list = ImGui::GetWindowDrawList();
    list->AddRectFilled({at.x + points(2), at.y + points(2)}, {end.x + points(2), end.y + points(2)}, 0x30000000, points(3));
    const ImU32 least = with(0) | paint::kBlack, most = with(255) | paint::kBlack;
    list->AddRectFilledMultiColor(at, end, least, most, most, least);
    list->AddRect(at, end, kEdge, points(3), points(2));
    const float x = at.x + static_cast<float>(value) / 255.0f * size.x, arrow = points(5);
    list->AddLine({x, at.y}, {x, end.y}, 0xFFFFFFFF, points(2.5f));
    for (const auto& [tip, base] : {std::pair{at.y, at.y - arrow}, {end.y, end.y + arrow}}) {
        list->AddTriangleFilled({x - arrow, base}, {x + arrow, base}, {x, tip}, 0xFFFFFFFF);
        list->AddTriangle({x - arrow, base}, {x + arrow, base}, {x, tip}, 0xFF000000, points(1.5f));
    }

    ImGui::InvisibleButton(kIds[channel], size);
    int next = value;
    if (const auto held = held_at()) next = paint::java_round(held->x * 255);
    if (const float wheel = wheel_on_item(); wheel != 0) next = std::clamp(value + paint::java_round(wheel * (ImGui::GetIO().KeyShift ? 10.f : 1.f)), 0, 255);
    if (next != value) hsv_ = paint::to_hsv(with(next));
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s = %d", kNames[channel], value);
}

// ---- Those used last

void ColorColumn::draw_recent() {
    if (recent_.empty()) return ImGui::TextDisabled("Colors appear here as you paint");
    const float side = points(kRecentSize);
    Rows rows(side);
    for (std::size_t i = 0; i < recent_.size(); ++i) {
        rows.next();
        const Color c = recent_[i];
        if (!swatch(std::format("##history_{}", i).c_str(), c, side)) continue;
        take(c);
        remember(c);
    }
}

// ---- The palettes

void ColorColumn::keep_palettes() {
    palettes_.write(preferences_);
    preferences_.save();
}

void ColorColumn::draw_palette() {
    switch (row_) {
        case Row::choose: draw_palette_choice(); break;
        case Row::create: draw_palette_name(); break;
        case Row::remove: draw_palette_question(); break;
    }
    ImGui::Spacing();
    draw_colors();
}

void ColorColumn::draw_palette_choice() {
    const float side = ImGui::GetFrameHeight(), gap = points(4);
    ImGui::SetNextItemWidth(std::max(points(80), ImGui::GetContentRegionAvail().x - 2 * (side + gap)));
    if (ImGui::BeginCombo("##palette_select", palettes_.active().name.c_str())) {
        std::string chosen;
        for (const auto& p : palettes_.all()) {
            if (ImGui::Selectable(p.name.c_str(), &p == &palettes_.active())) chosen = p.name;
        }
        if (!chosen.empty() && palettes_.activate(chosen)) keep_palettes();
        ImGui::EndCombo();
    }
    ImGui::SameLine(0, gap);
    if (ImGui::Button("+##pal_new", {side, side})) {
        name_.fill(0);
        name_error_.clear();
        focus_name_ = true;
        row_ = Row::create;
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("New palette");
    ImGui::SameLine(0, gap);
    const bool several = palettes_.all().size() > 1;
    ImGui::BeginDisabled(!several);
    if (ImGui::Button("-##pal_delete", {side, side})) row_ = Row::remove;
    ImGui::EndDisabled();
    if (several && ImGui::IsItemHovered()) ImGui::SetTooltip("Delete palette \"%s\"", palettes_.active().name.c_str());
}

void ColorColumn::draw_palette_name() {
    const auto width = [](const char* label) { return ImGui::CalcTextSize(label).x + points(16); };
    const float gap = points(4);
    if (std::exchange(focus_name_, false)) ImGui::SetKeyboardFocusHere();
    ImGui::SetNextItemWidth(std::max(points(80), ImGui::GetContentRegionAvail().x - width("Create") - width("Cancel") - 2 * gap));
    ImGui::InputTextWithHint("##pal_name", "Palette name", name_.data(), name_.size());
    bool create = ImGui::IsItemDeactivated() && (ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter));
    ImGui::SameLine(0, gap);
    create |= ImGui::Button("Create##pal_create");
    ImGui::SameLine(0, gap);
    const bool cancel = ImGui::Button("Cancel##pal_create_cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape);
    if (create) {
        std::string_view name = name_.data();
        while (name.starts_with(' ')) name.remove_prefix(1);
        while (name.ends_with(' ')) name.remove_suffix(1);
        if (palettes_.create(name)) {
            keep_palettes();
            row_ = Row::choose;
        } else {
            name_error_ = name.empty() ? "Enter a palette name" : std::format("\"{}\" already exists", name);
            focus_name_ = true;
        }
    }
    if (cancel) row_ = Row::choose;
    if (row_ == Row::choose) name_error_.clear();
    if (!name_error_.empty()) ImGui::TextColored(tone(Tone::error), "%s", name_error_.c_str());
}

void ColorColumn::draw_palette_question() {
    ImGui::TextDisabled("Delete \"%s\"?", palettes_.active().name.c_str());
    ImGui::SameLine(0, points(8));
    if (ImGui::Button("Delete##pal_delete_yes")) {
        if (palettes_.remove(std::string(palettes_.active().name))) keep_palettes();
        row_ = Row::choose;
    }
    ImGui::SameLine(0, points(4));
    if (ImGui::Button("Cancel##pal_delete_no") || ImGui::IsKeyPressed(ImGuiKey_Escape)) row_ = Row::choose;
}

void ColorColumn::draw_colors() {
    Rows rows(points(kPaletteSize));
    for (int i = 0; i < static_cast<int>(palettes_.colors().size()); ++i) {
        rows.next();
        draw_color(i);
    }
    rows.next();
    draw_add();
}

void ColorColumn::draw_color(int i) {
    const Color c = palettes_.colors()[static_cast<std::size_t>(i)];
    const float side = points(kPaletteSize), half = side / 2, line = points(1);
    ImDrawList* const list = ImGui::GetWindowDrawList();
    ImGui::PushID(i);
    const ImVec2 at = ImGui::GetCursorScreenPos(), end = square_of(at, side);
    ImGui::InvisibleButton("##swatch", {side, side});
    const bool hovered = ImGui::IsItemHovered();
    if (ImGui::IsItemClicked(0)) {
        palettes_.choose(i);
        take(c);
    }
    if (paint::alpha(c) < 0xFF) {
        for (int part = 0; part < 4; ++part) {
            const ImVec2 from{at.x + (part % 2 ? half : 0), at.y + (part / 2 ? half : 0)};
            list->AddRectFilled(from, square_of(from, half), part == 0 || part == 3 ? 0xFFAAAAAA : 0xFF666666);
        }
    }
    list->AddRectFilled(at, end, c);
    list->AddRect(at, end, 0xFF000000);
    if (i == palettes_.chosen()) list->AddRect({at.x - line, at.y - line}, {end.x + line, end.y + line}, 0xFFFFFFFF, 0, points(2));
    else if (hovered) list->AddRect(at, end, 0xFFCCCCCC, 0, points(1.5f));
    if (ImGui::BeginPopupContextItem("##swatch_ctx")) {
        if (ImGui::MenuItem("Replace with current color")) {
            palettes_.replace(i, color());
            keep_palettes();
        }
        if (ImGui::MenuItem("Remove")) {
            palettes_.erase(i);
            keep_palettes();
        }
        ImGui::EndPopup();
    }
    ImGui::PopID();
}

void ColorColumn::draw_add() {
    const float side = points(kPaletteSize), arm = side * 0.25f;
    const ImVec2 at = ImGui::GetCursorScreenPos(), middle{at.x + side / 2, at.y + side / 2};
    ImGui::InvisibleButton("##palette_add", {side, side});
    const ImU32 edge = ImGui::IsItemHovered() ? 0xFFCCCCCC : 0xFF777777;
    ImDrawList* const list = ImGui::GetWindowDrawList();
    list->AddRect(at, square_of(at, side), edge);
    list->AddLine({middle.x - arm, middle.y}, {middle.x + arm, middle.y}, edge, points(1.5f));
    list->AddLine({middle.x, middle.y - arm}, {middle.x, middle.y + arm}, edge, points(1.5f));
    if (ImGui::IsItemClicked(0)) {
        palettes_.add(color());
        keep_palettes();
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Add current color to palette");
}

}  // namespace mason::editor
