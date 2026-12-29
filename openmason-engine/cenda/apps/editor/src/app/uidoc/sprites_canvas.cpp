#include "app/uidoc/sprites_canvas.hpp"

#include "app/cards.hpp"

#include <algorithm>
#include <cmath>
#include <string>

namespace mason::editor::uiwork {

using namespace uidoc;

namespace {

constexpr ImU32 kRegion = IM_COL32(0x6A, 0xB4, 0xFF, 0xC8), kChosen = IM_COL32(0xFF, 0xC8, 0x32, 0xFF), kSlice = IM_COL32(0xFF, 0x50, 0xC8, 0xFF),
                kFrame = IM_COL32(0x90, 0xFF, 0x90, 0xA0), kCheckerA = IM_COL32(0x3A, 0x3A, 0x3A, 0xFF), kCheckerB = IM_COL32(0x30, 0x30, 0x30, 0xFF);

void dashed_line(ImDrawList* dl, ImVec2 from, ImVec2 to) {  // upright or level
    const bool level = from.y == to.y;
    float& moves = level ? from.x : from.y;
    const float end = level ? to.x : to.y;
    for (; moves < end; moves += 6) {
        const float stop = std::min(moves + 3, end);
        dl->AddLine(from, level ? ImVec2{stop, from.y} : ImVec2{from.x, stop}, kSlice, 1.5f);
    }
}

}  // namespace

void SpritesCanvas::draw(SheetDraft& draft, const SheetTexture& texture) {
    const ImVec2 room = ImGui::GetContentRegionAvail(), corner = ImGui::GetCursorScreenPos();
    if (fits_ && (room.x != fitted_for_.x || room.y != fitted_for_.y)) {  // the first frames have the size of before the panel was docked
        zoom_ = -1;
        fitted_for_ = room;
    }
    at_.width = texture.width();
    at_.height = texture.height();
    const auto width = static_cast<float>(at_.width), height = static_cast<float>(at_.height);
    if (zoom_ <= 0 && at_.width > 0) {
        zoom_ = std::max(1.f, std::floor(std::min((room.x - 16) / width, (room.y - 16) / height)));
        pan_x_ = (room.x - width * zoom_) / 2;
        pan_y_ = (room.y - height * zoom_) / 2;
    }
    ImGui::InvisibleButton("##canvasHit", {std::max(1.f, room.x), std::max(1.f, room.y)},
                           ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
    const bool hovered = ImGui::IsItemHovered();
    at_.x = corner.x + pan_x_;
    at_.y = corner.y + pan_y_;
    at_.zoom = zoom_;
    ImDrawList* const dl = ImGui::GetWindowDrawList();
    dl->PushClipRect(corner, {corner.x + room.x, corner.y + room.y}, true);
    draw_picture(dl, draft, texture);
    if (const author::SheetSprite* const s = draft.selected_sprite()) draw_chosen(dl, *s);
    dl->PopClipRect();
    mouse(draft, hovered, corner);
}

void SpritesCanvas::draw_picture(ImDrawList* dl, const SheetDraft& draft, const SheetTexture& texture) const {
    const ImVec2 low = on_screen(0, 0), high = on_screen(static_cast<float>(at_.width), static_cast<float>(at_.height));
    const float cell = std::max(4.f, at_.zoom * 4);
    const ImVec2 seen_low = dl->GetClipRectMin(), seen_high = dl->GetClipRectMax();
    const auto first = [&](float clip, float from) { return std::max(0, static_cast<int>((clip - from) / cell)); };
    for (int row = first(seen_low.y, low.y); low.y + static_cast<float>(row) * cell < std::min(high.y, seen_high.y); row++) {
        for (int column = first(seen_low.x, low.x); low.x + static_cast<float>(column) * cell < std::min(high.x, seen_high.x); column++) {
            const ImVec2 at{low.x + static_cast<float>(column) * cell, low.y + static_cast<float>(row) * cell};
            dl->AddRectFilled(at, {std::min(at.x + cell, high.x), std::min(at.y + cell, high.y)}, (row + column) % 2 == 1 ? kCheckerA : kCheckerB);
        }
    }
    dl->AddImage(texture.begin(dl), low, high);
    texture.end(dl);
    if (at_.zoom >= 8) {
        for (int i = 0; i <= at_.width; i++) dl->AddLine(on_screen(static_cast<float>(i), 0), {on_screen(static_cast<float>(i), 0).x, high.y}, kSpriteGrid);
        for (int i = 0; i <= at_.height; i++) dl->AddLine(on_screen(0, static_cast<float>(i)), {high.x, on_screen(0, static_cast<float>(i)).y}, kSpriteGrid);
    }
    const author::SheetCheck check = draft.check(at_.width, at_.height);
    for (const author::SheetSprite& s : draft.sheet().sprites) {
        if (s.name == draft.selected()) continue;
        const bool fits = std::ranges::find(check.regions, s.name) == check.regions.end();
        dl->AddRect(on_screen(static_cast<float>(s.x), static_cast<float>(s.y)), on_screen(static_cast<float>(s.x + s.w), static_cast<float>(s.y + s.h)), fits ? kRegion : kSpriteError);
    }
}

void SpritesCanvas::draw_chosen(ImDrawList* dl, const author::SheetSprite& s) const {
    const auto place = [&](int x, int y) { return on_screen(static_cast<float>(x), static_cast<float>(y)); };
    int number = 0;
    for (const author::SheetFrame& f : s.frames) {
        const ImVec2 at = place(f.x, f.y);
        dl->AddRect(at, place(f.x + s.w, f.y + s.h), kFrame);
        dl->AddText({at.x + 2, at.y + 1}, kFrame, std::to_string(++number).c_str());
    }
    const ImVec2 low = place(s.x, s.y), high = place(s.x + s.w, s.y + s.h);
    dl->AddRect(low, high, kChosen, 0.f, 0, 2.f);
    if (!s.slice.none()) {
        for (const float x : {place(s.x + s.slice.left, 0).x, place(s.x + s.w - s.slice.right, 0).x}) dashed_line(dl, {x, low.y}, {x, high.y});
        for (const float y : {place(0, s.y + s.slice.top).y, place(0, s.y + s.h - s.slice.bottom).y}) dashed_line(dl, {low.x, y}, {high.x, y});
    }
    dl->AddCircle({low.x + static_cast<float>(s.pivot_x) * (high.x - low.x), low.y + static_cast<float>(s.pivot_y) * (high.y - low.y)}, 4, kChosen, 12, 1.5f);
}

void SpritesCanvas::mouse(SheetDraft& draft, bool hovered, ImVec2 corner) {
    const ImGuiIO& io = ImGui::GetIO();
    const ImVec2 m = io.MousePos;
    if (hovered && io.MouseWheel != 0 && !dragging()) {
        const float next = std::clamp(zoom_ * (io.MouseWheel > 0 ? 1.25f : 0.8f), 0.5f, 64.f);
        fits_ = false;
        pan_x_ = m.x - corner.x - (m.x - at_.x) * next / zoom_;
        pan_y_ = m.y - corner.y - (m.y - at_.y) * next / zoom_;
        zoom_ = next;
    }
    if (const int x = at_.texel_x(m.x), y = at_.texel_y(m.y); hovered && !dragging() && at_.inside(x, y)) ImGui::SetTooltip("%d, %d", x, y);
    if (ImGui::IsItemActivated()) {
        if (ImGui::IsMouseDown(ImGuiMouseButton_Right) || ImGui::IsMouseDown(ImGuiMouseButton_Middle)) drag_.pan();
        else drag_.begin(draft, at_, m.x, m.y, points(5));
    }
    if (ImGui::IsItemActive() && drag_.what() == SheetDrag::What::pan) {
        if (io.MouseDelta.x != 0 || io.MouseDelta.y != 0) fits_ = false;
        pan_x_ += io.MouseDelta.x;
        pan_y_ += io.MouseDelta.y;
    } else if (ImGui::IsItemActive()) {
        drag_.to(draft, at_, m.x, m.y);
    }
    if (ImGui::IsItemDeactivated()) drag_.end(draft, at_, m.x, m.y);
}

}  // namespace mason::editor::uiwork
