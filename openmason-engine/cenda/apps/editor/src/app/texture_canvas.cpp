#include "app/texture_canvas.hpp"

#include <glad/gl.h>

#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace mason::editor {

using paint::Box;
using paint::Grip;
using paint::Mirror;
using paint::Move;
using paint::ToolId;

namespace {

constexpr float kSquare = 8;  // of the checker, on the screen
constexpr ImU32 kLight = IM_COL32(204, 204, 204, 255), kDark = IM_COL32(153, 153, 153, 255);

ImU32 accent(float alpha) {
    ImVec4 c = ImGui::GetStyleColorVec4(ImGuiCol_HeaderActive);
    c.w = alpha;
    return ImGui::ColorConvertFloat4ToU32(c);
}

// Only the squares that can be seen.
void draw_checker(ImDrawList& draw, ImVec2 from, ImVec2 to) {
    const ImVec2 low = draw.GetClipRectMin(), high = draw.GetClipRectMax();
    const auto first = [](float clip, float start) { return std::max(0, static_cast<int>((clip - start) / kSquare)); };
    for (int y = first(low.y, from.y); from.y + static_cast<float>(y) * kSquare < std::min(to.y, high.y); ++y) {
        for (int x = first(low.x, from.x); from.x + static_cast<float>(x) * kSquare < std::min(to.x, high.x); ++x) {
            const ImVec2 at{from.x + static_cast<float>(x) * kSquare, from.y + static_cast<float>(y) * kSquare};
            draw.AddRectFilled(at, {std::min(at.x + kSquare, to.x), std::min(at.y + kSquare, to.y)}, (x + y) % 2 == 0 ? kLight : kDark);
        }
    }
}

}  // namespace

TextureCanvas::~TextureCanvas() {
    if (texture_) glDeleteTextures(1, &texture_);
}

void TextureCanvas::upload(const std::shared_ptr<const paint::Pixels>& picture) {
    if (shown_ == picture) return;
    shown_ = picture;
    if (!texture_ || width_ != picture->width() || height_ != picture->height()) {
        if (!texture_) glGenTextures(1, &texture_);
        width_ = picture->width(), height_ = picture->height();
        glBindTexture(GL_TEXTURE_2D, texture_);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width_, height_, 0, GL_RGBA, GL_UNSIGNED_BYTE, picture->all().data());
    } else {
        glBindTexture(GL_TEXTURE_2D, texture_);
        glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width_, height_, GL_RGBA, GL_UNSIGNED_BYTE, picture->all().data());
    }
    glBindTexture(GL_TEXTURE_2D, 0);
}

void TextureCanvas::draw(paint::Painter& painter, bool grid, float grid_opacity) {
    ImGui::BeginChild("##canvas_area");
    const paint::CanvasView& view = painter.texture()->view;
    const int width = painter.texture()->width(), height = painter.texture()->height();
    const ImVec2 size{static_cast<float>(width) * view.zoom, static_cast<float>(height) * view.zoom}, room = ImGui::GetContentRegionAvail();
    const ImVec2 middle{std::max(0.f, (room.x - size.x) / 2), std::max(0.f, (room.y - size.y) / 2)}, corner = ImGui::GetCursorScreenPos();
    on_ = {corner.x + middle.x, corner.y + middle.y, view.zoom, view.pan_x, view.pan_y};

    const bool hovered = ImGui::IsWindowHovered();
    const ImVec2 mouse = ImGui::GetMousePos();
    const paint::Point under = view.pixel(mouse.x, mouse.y, on_.x, on_.y);
    hovered_ = hovered && under.x >= 0 && under.y >= 0 && under.x < width && under.y < height ? std::optional(under) : std::nullopt;

    upload(painter.shown());
    ImGui::SetCursorPos({middle.x + view.pan_x, middle.y + view.pan_y});
    const ImVec2 from = ImGui::GetCursorScreenPos(), to{from.x + size.x, from.y + size.y};
    ImDrawList& draw = *ImGui::GetWindowDrawList();
    draw_checker(draw, from, to);
    if (grid && view.zoom >= 3) draw_grid(width, height, grid_opacity);  // closer together it would hide the texture
    draw.AddCallback(ImGui::GetPlatformIO().DrawCallback_SetSamplerNearest, nullptr);
    ImGui::Image(static_cast<ImTextureID>(texture_), size);
    draw.AddCallback(ImGui::GetPlatformIO().DrawCallback_SetSamplerLinear, nullptr);
    if (painter.symmetry.active() && painter.symmetry.show_axes) draw_axes(painter.symmetry, width, height);
    draw_selection(painter);
    draw.AddRect(from, to, IM_COL32_BLACK);

    Move& move = painter.moving();
    const bool turning = painter.tool().id() == ToolId::move && move.turning();
    if (painter.tool().id() == ToolId::move) {
        if (turning) move.turn(ImGui::GetIO().MouseDelta.x);
        const paint::SelectionPtr selected = painter.texture()->selection();
        const bool any = selected && !selected->empty();
        move.hovered = any ? paint::grip_at(mouse.x, mouse.y, selected->bounds(), move.placement(), on_) : Grip::none;
        if (any) draw_grips(move, selected->bounds());
    }
    if (hovered || turning) take_mouse(painter);
    catch_mouse(painter.tool().id() == ToolId::move && move.turning());
    ImGui::EndChild();
}

void TextureCanvas::take_mouse(paint::Painter& painter) {
    const ImGuiIO& io = ImGui::GetIO();
    paint::CanvasView& view = painter.texture()->view;
    if (io.MouseWheel > 0) view.zoom_in();
    else if (io.MouseWheel < 0) view.zoom_out();

    const bool pans = ImGui::IsMouseDown(ImGuiMouseButton_Middle) ||
                      (ImGui::IsMouseDown(ImGuiMouseButton_Left) && painter.tool().id() == ToolId::grabber && painter.get<paint::Grabber>(ToolId::grabber).held());
    if (pans && panning_) view.pan_x += io.MousePos.x - last_mouse_.x, view.pan_y += io.MousePos.y - last_mouse_.y;
    panning_ = pans;
    last_mouse_ = io.MousePos;

    painter.mouse({view.pixel(io.MousePos.x, io.MousePos.y, on_.x, on_.y), ImGui::IsMouseDown(ImGuiMouseButton_Left), ImGui::IsMouseDown(ImGuiMouseButton_Right),
                   panning_, io.KeyShift, io.KeyCtrl, io.KeyAlt});
}

void TextureCanvas::catch_mouse(bool caught) {
    if (caught == (caught_ != nullptr)) return;
    if (caught) {
        caught_ = static_cast<GLFWwindow*>(ImGui::GetWindowViewport()->PlatformHandle);
        if (!caught_) return;
        glfwGetCursorPos(caught_, &caught_x_, &caught_y_);
        glfwSetInputMode(caught_, GLFW_CURSOR, GLFW_CURSOR_DISABLED);
    } else {
        glfwSetInputMode(caught_, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
        glfwSetCursorPos(caught_, caught_x_, caught_y_);
        caught_ = nullptr;
    }
}

// ---- What lies over the texture

void TextureCanvas::draw_grid(int width, int height, float opacity) const {
    ImDrawList& draw = *ImGui::GetWindowDrawList();
    const int strong = static_cast<int>(opacity * 255.0f);
    const ImU32 each = IM_COL32(0, 0, 0, static_cast<int>(static_cast<float>(strong) * 0.6f)), fourth = IM_COL32(0, 0, 0, strong);
    const auto w = static_cast<float>(width), h = static_cast<float>(height);
    for (int x = 0; x <= width; ++x) draw.AddLine(at(static_cast<float>(x), 0), at(static_cast<float>(x), h), x % 4 == 0 ? fourth : each, 1.5f);
    for (int y = 0; y <= height; ++y) draw.AddLine(at(0, static_cast<float>(y)), at(w, static_cast<float>(y)), y % 4 == 0 ? fourth : each, 1.5f);
}

void TextureCanvas::draw_axes(const paint::Symmetry& symmetry, int width, int height) const {
    ImDrawList& draw = *ImGui::GetWindowDrawList();
    const auto w = static_cast<float>(width), h = static_cast<float>(height);
    const float x = w / 2 + static_cast<float>(symmetry.offset_x), y = h / 2 + static_cast<float>(symmetry.offset_y);
    if (symmetry.mode != Mirror::vertical) draw.AddLine(at(0, y), at(w, y), IM_COL32(255, 0, 0, 180), 2);
    if (symmetry.mode != Mirror::horizontal) draw.AddLine(at(x, 0), at(x, h), IM_COL32(0, 100, 255, 180), 2);
}

void TextureCanvas::draw_selection(const paint::Painter& painter) const {
    ImDrawList& draw = *ImGui::GetWindowDrawList();
    const auto corners = [&](const Box& b) {
        return std::pair(at(static_cast<float>(b.x), static_cast<float>(b.y)), at(static_cast<float>(b.x + b.w), static_cast<float>(b.y + b.h)));
    };
    if (painter.tool().id() == ToolId::rectangle) {
        if (const auto s = painter.get<paint::RectangleSelect>(ToolId::rectangle).shown()) {
            const auto [from, to] = corners(s->bounds());
            draw.AddRectFilled(from, to, accent(0.1f));
            draw.AddRect(from, to, accent(0.7f), 0.f, 2.f);
            return;
        }
    }
    const paint::SelectionPtr s = painter.shown_selection();
    if (!s || s->empty()) return;
    const Box& b = s->bounds();
    if (s->kind() == paint::Selection::Kind::rectangle) {
        const auto [from, to] = corners(b);
        draw.AddRect(from, to, accent(1), 0.f, 2.f);
        const float inset = std::max(1.f, on_.zoom * 0.1f);
        draw.AddRect({from.x + inset, from.y + inset}, {to.x - inset, to.y - inset}, IM_COL32(255, 255, 255, 200));
        return;
    }
    const ImU32 fill = accent(on_.zoom < 1.5f ? 0.15f : 0.25f), rim = accent(1);
    for (int y = b.y; y < b.y + b.h; ++y) {
        for (int x = b.x; x < b.x + b.w; ++x) {
            if (!s->contains(x, y)) continue;
            const ImVec2 from = at(static_cast<float>(x), static_cast<float>(y)), to{from.x + on_.zoom, from.y + on_.zoom};
            draw.AddRectFilled(from, to, fill);
            if (!s->contains(x - 1, y)) draw.AddLine(from, {from.x, to.y}, rim);
            if (!s->contains(x + 1, y)) draw.AddLine({to.x, from.y}, to, rim);
            if (!s->contains(x, y - 1)) draw.AddLine(from, {to.x, from.y}, rim);
            if (!s->contains(x, y + 1)) draw.AddLine({from.x, to.y}, to, rim);
        }
    }
}

void TextureCanvas::draw_grips(const Move& move, const Box& box) const {
    ImDrawList& draw = *ImGui::GetWindowDrawList();
    const paint::Placement p = move.placement();
    const auto place = [&](Grip g) {
        const auto s = paint::grip_on_screen(g, box, p, on_);
        return ImVec2{s[0], s[1]};
    };
    const auto corner = paint::corners_on_screen(box, p, on_);
    constexpr ImU32 kFrame = IM_COL32(61, 61, 61, 255), kHoverRim = IM_COL32(0, 119, 204, 255), kRim = IM_COL32_BLACK;
    for (std::size_t i = 0; i < 4; ++i) {
        const auto &a = corner[i], &b = corner[(i + 1) % 4];
        draw.AddLine({a[0], a[1]}, {b[0], b[1]}, kFrame, 2);
    }
    const auto on = [&](Grip g) { return move.hovered == g || move.held() == g; };
    draw.AddLine(place(Grip::north), place(Grip::rotate), on(Grip::rotate) ? kHoverRim : kRim, 1.5f);
    for (const Grip g : paint::kGrips) {
        const ImVec2 c = place(g);
        const bool held = move.held() == g, hovered = move.hovered == g;
        const ImU32 fill = held ? IM_COL32(0, 119, 255, 255) : hovered ? IM_COL32(64, 170, 255, 255) : IM_COL32_WHITE;
        const ImU32 rim = held ? IM_COL32(0, 85, 170, 255) : hovered ? kHoverRim : kRim;
        const float size = held ? 10 : 8;
        if (g == Grip::pivot) {
            draw.AddCircle(c, 5, on(g) ? kHoverRim : kFrame, 16, 1.5f);
            draw.AddCircleFilled(c, 2, on(g) ? kHoverRim : kFrame, 12);
        } else if (g == Grip::rotate) {
            const float radius = size * 0.6f;
            draw.AddCircleFilled(c, radius, fill, 16);
            draw.AddCircle(c, radius, rim, 16, 1.5f);
            draw.AddCircle(c, radius * 0.6f, rim, 12, 1.2f);
        } else {
            const float half = size * 0.5f;
            draw.AddRectFilled({c.x - half, c.y - half}, {c.x + half, c.y + half}, fill, 1);
            draw.AddRect({c.x - half, c.y - half}, {c.x + half, c.y + half}, rim, 1.f, 1.5f);
        }
    }
}

}  // namespace mason::editor
