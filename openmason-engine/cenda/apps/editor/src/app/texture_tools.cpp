#include "app/texture_tools.hpp"

#include "app/cards.hpp"
#include "core/embedded.hpp"
#include "omformat/image.hpp"
#include "paint/palette.hpp"

#include <algorithm>
#include <cmath>
#include <format>
#include <utility>

namespace mason::editor {

namespace {

using paint::Color;
using paint::ToolId;

constexpr float kCell = 34, kBetweenCells = 4, kIcon = 24, kLine = 1.5f;
constexpr int kFirstOtherShape = 10;  // in a sheet: after the tools, of which "Shapes" is a rectangle

int icon_of(const paint::Painter& painter, ToolId id) {
    const auto shape = static_cast<int>(painter.shapes().shape);
    return id == ToolId::shapes && shape > 0 ? kFirstOtherShape - 1 + shape : static_cast<int>(id);
}

// ---- Colours, rounded as Java does

Color style_color(ImGuiCol which) { return ImGui::ColorConvertFloat4ToU32(ImGui::GetStyleColorVec4(which)); }
Color with_alpha(Color c, float alpha) { return (c & 0x00FFFFFF) | static_cast<Color>(paint::java_round(alpha * 255)) << 24; }

template <typename Fn>
Color each_part(Color c, const Fn& change) {
    Color out = 0;
    for (int shift = 0; shift < 32; shift += 8) out |= static_cast<Color>(change(static_cast<float>(c >> shift & 0xFF), shift)) << shift;
    return out;
}
Color darker(Color c, float by) {
    return each_part(c, [by](float v, int shift) { return shift == 24 ? v : v * (1 - by); });
}
Color between(Color a, Color b, float t) {
    return each_part(a, [b, t](float v, int shift) { return v + (static_cast<float>(b >> shift & 0xFF) - v) * t; });
}

// What a cell looks like.
struct Look {
    Color fill, line;
};
std::array<Look, 3> looks() {
    const Color hover = style_color(ImGuiCol_FrameBgHovered), border = style_color(ImGuiCol_Border), accent = style_color(ImGuiCol_HeaderActive);
    return {{{with_alpha(hover, 0.4f), border},
             {with_alpha(hover, 0.9f), between(border, with_alpha(accent, 0.85f), 0.6f)},
             {with_alpha(accent, 1), darker(with_alpha(accent, 1), 0.25f)}}};
}

}  // namespace

// ---- The strip

ToolStrip::~ToolStrip() {
    for (const unsigned texture : shapes_) {
        if (texture) glDeleteTextures(1, &texture);
    }
}

ToolStrip::Sheet ToolStrip::Sheet::read(const char* name) {
    const auto bytes = embedded_file(name);
    cenda::omformat::RgbaImage image;
    if (!bytes || !cenda::omformat::decode_image(std::as_bytes(std::span<const char>(bytes->data(), bytes->size())), image)) return {};
    return {image.width, std::move(image.pixels)};
}

void ToolStrip::draw(paint::Painter& painter) {
    if (!std::exchange(tried_, true)) {
        small_ = Sheet::read("/icons/tools-24.png");
        large_ = Sheet::read("/icons/tools-96.png");
        shapes_ = {load_icon("/icons/shape-rectangle.png"), load_icon("/icons/shape-ellipse.png"), load_icon("/icons/shape-triangle.png")};
    }
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {0, 0});  // tooltips and the menu sit this close here
    ImGui::BeginChild("##toolbar_panel");
    ImGui::Spacing();
    const float indent = std::max(0.f, (ImGui::GetContentRegionAvail().x - points(kCell)) / 2);
    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::min(indent, points(6)));

    const auto& tools = painter.tools();
    const ImVec2 at = ImGui::GetCursorScreenPos(), size{points(kCell), points(static_cast<float>(tools.size()) * (kCell + kBetweenCells))};
    ImGui::InvisibleButton("##tools", size);
    int hovered = -1;
    if (ImGui::IsItemHovered()) {
        const float y = (ImGui::GetMousePos().y - at.y) / points(1);
        const int cell = static_cast<int>(y / (kCell + kBetweenCells));
        if (cell >= 0 && cell < static_cast<int>(tools.size()) && y - static_cast<float>(cell) * (kCell + kBetweenCells) <= kCell) hovered = cell;
    }
    paint_strip(painter, hovered);
    ImGui::GetWindowDrawList()->AddImage(strip_.texture(), at, {at.x + size.x, at.y + size.y});

    if (hovered >= 0) {
        const paint::Tool& tool = *tools[static_cast<std::size_t>(hovered)];
        const bool shapes = tool.id() == ToolId::shapes;
        if (ImGui::IsItemClicked(0)) painter.take(tool.id());
        if (shapes && ImGui::IsItemClicked(1)) ImGui::OpenPopup("##ShapeVariantPopup");
        ImGui::SetTooltip("%s%s", shapes ? painter.shapes().shape_name() : tool.name(), shapes ? " (right-click for more shapes)" : "");
    }
    if (ImGui::BeginPopup("##ShapeVariantPopup")) {
        draw_shapes(painter);
        ImGui::EndPopup();
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
}

void ToolStrip::paint_strip(const paint::Painter& painter, int hovered) {
    const auto colors = looks();
    const int chosen = static_cast<int>(painter.tool().id()), count = static_cast<int>(painter.tools().size());
    std::vector<float> shows{static_cast<float>(chosen), static_cast<float>(hovered), static_cast<float>(painter.shapes().shape)};
    for (const Look& look : colors) {
        for (const Color c : {look.fill, look.line}) shows.insert(shows.end(), {static_cast<float>(c & 0xFFFFFF), static_cast<float>(c >> 24)});
    }
    if (!strip_.begin(kCell, static_cast<float>(count) * (kCell + kBetweenCells), points(1), std::move(shows))) return;
    for (int i = 0; i < count; ++i) {
        const float top = static_cast<float>(i) * (kCell + kBetweenCells), in = kLine / 2, icon = (kCell - kIcon) / 2;
        const Look& look = colors[i == chosen ? 2 : i == hovered ? 1 : 0];
        const SmallPicture::Shape cell{in, top + in, kCell - in, top + kCell - in, 6};
        strip_.fill(cell, look.fill);
        strip_.stroke(cell, kLine, look.line);
        paint_icon(icon_of(painter, painter.tools()[static_cast<std::size_t>(i)]->id()), icon, top + icon);
    }
}

// Each pixel is the mean of those of the sheet that fall into it.
void ToolStrip::paint_icon(int icon, float x, float y) {
    const float scale = points(1);
    const int side = paint::java_round(kIcon * scale), left = paint::java_round(x * scale), top = paint::java_round(y * scale);
    const Sheet& from = side == small_.side ? small_ : large_;
    if (from.side == 0) return;
    for (int py = 0; py < side; ++py) {
        for (int px = 0; px < side; ++px) {
            const auto range = [&](int p) { return std::pair{p * from.side / side, std::max(p * from.side / side + 1, (p + 1) * from.side / side)}; };
            const auto [x0, x1] = range(px);
            const auto [y0, y1] = range(py);
            SmallPicture::Paint sum;
            for (int sy = y0; sy < y1; ++sy) {
                for (int sx = x0; sx < x1; ++sx) {
                    const unsigned char* const c = &from.pixels[static_cast<std::size_t>(((icon * from.side + sy) * from.side + sx) * 4)];
                    const auto p = SmallPicture::Paint::of(paint::pack(c[0], c[1], c[2], c[3]));
                    sum = {sum.r + p.r, sum.g + p.g, sum.b + p.b, sum.a + p.a};
                }
            }
            strip_.put(left + px, top + py, sum * (1.f / static_cast<float>((x1 - x0) * (y1 - y0))));
        }
    }
}

void ToolStrip::draw_shapes(paint::Painter& painter) {
    for (std::size_t i = 0; i < shapes_.size(); ++i) {
        const auto shape = static_cast<paint::Shapes::Shape>(i);
        const bool on = painter.shapes().shape == shape;
        if (on) {
            ImVec4 accent = ImGui::GetStyleColorVec4(ImGuiCol_HeaderActive);
            for (const auto& [part, alpha] : {std::pair{ImGuiCol_Button, 0.6f}, {ImGuiCol_ButtonHovered, 0.78f}, {ImGuiCol_ButtonActive, 0.9f}}) {
                accent.w = alpha;
                ImGui::PushStyleColor(part, accent);
            }
            ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, points(3));
            ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0);
        }
        const bool pressed = ImGui::ImageButton(paint::Shapes::kNames[i], ImTextureID(shapes_[i]), {points(20), points(20)});
        if (on) {
            ImGui::PopStyleVar(2);
            ImGui::PopStyleColor(3);
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", paint::Shapes::kNames[i]);
        if (!pressed) continue;
        painter.shapes().shape = shape;
        ImGui::CloseCurrentPopup();
    }
}

// ---- What the tool can be set to

namespace {

constexpr float kBetweenOptions = 15;

void next_option() { ImGui::SameLine(0, points(kBetweenOptions)); }

// With this many digits, halves away from zero as Java writes them.
std::string digits(double v, int count) {
    const double unit = std::pow(10.0, count);
    return std::format("{:.{}f}", std::copysign(std::floor(std::abs(v) * unit + 0.5) / unit, v), count);
}

void move_options(const paint::Move& move) {
    const paint::Placement now = move.placement();
    ImGui::Text("Move \u0394(%s, %s) px", digits(now.x, 1).c_str(), digits(now.y, 1).c_str());
    next_option();
    ImGui::Text("Scale %s \u00d7 %s", digits(now.scale_x, 3).c_str(), digits(now.scale_y, 3).c_str());
    next_option();
    ImGui::Text("Rotate %s\u00b0", digits(now.degrees, 1).c_str());
    if (!move.floats()) return;
    next_option();
    ImGui::TextUnformatted("Preview active");
}

void shape_options(paint::Painter& painter, Preferences& preferences) {
    ImGui::TextDisabled("Shape:");
    next_option();
    ImGui::TextUnformatted(painter.shapes().shape_name());
    next_option();
    if (!ImGui::Checkbox("Fill", &painter.fill_shapes)) return;
    preferences.set(paint::pref::kFillShapes, painter.fill_shapes);
    preferences.save();
}

void brush_options(int& size) {
    ImGui::TextDisabled("Brush Size:");
    next_option();
    ImGui::SetNextItemWidth(points(150));
    if (ImGui::SliderInt("##BrushSize", &size, 1, paint::kMostBrush, "%d px")) size = std::clamp(size, 1, paint::kMostBrush);
}

}  // namespace

void draw_tool_options(paint::Painter& painter, Preferences& preferences) {
    painter.fill_shapes = preferences.flag(paint::pref::kFillShapes, true);
    const float height = points(kToolOptionsHeight);
    if (ImGui::BeginChild("##ToolOptionsBar", {0, height}, ImGuiChildFlags_None,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoTitleBar)) {
        paint::Tool& tool = painter.tool();
        ImGui::SetCursorPos({points(10), (height - ImGui::GetFrameHeight()) / 2});
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("%s", tool.name());
        const bool moves = tool.id() == ToolId::move, shapes = tool.id() == ToolId::shapes;
        if (moves || shapes || tool.brush()) {
            next_option();
            ImGui::TextDisabled("|");
            next_option();
        }
        if (moves) move_options(painter.moving());
        else if (shapes) shape_options(painter, preferences);
        else if (tool.brush()) brush_options(*tool.brush());
        ImGui::Separator();
    }
    ImGui::EndChild();
}

}  // namespace mason::editor
