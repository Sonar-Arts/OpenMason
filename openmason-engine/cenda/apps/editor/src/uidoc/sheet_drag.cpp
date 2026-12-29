#include "uidoc/sheet_drag.hpp"

#include <algorithm>
#include <cmath>

namespace mason::editor::uidoc {

using Sprite = author::SheetSprite;

int SheetPlace::texel_x(float at) const { return static_cast<int>(std::floor((at - x) / zoom)); }
int SheetPlace::texel_y(float at) const { return static_cast<int>(std::floor((at - y) / zoom)); }

int within(int v, int low, int high) { return high < low ? low : std::clamp(v, low, high); }

void SheetDrag::begin(SheetDraft& draft, const SheetPlace& at, float x, float y, float grip) {
    from_x_ = at.texel_x(x);
    from_y_ = at.texel_y(y);
    const auto take = [&](What what, const Sprite& s, int sides = 0) {
        what_ = what;
        sides_ = sides;
        was_ = s;
    };
    if (const Sprite* const s = draft.selected_sprite()) {
        const auto on_x = [&](int texel) { return at.x + static_cast<float>(texel) * at.zoom; };
        const auto on_y = [&](int texel) { return at.y + static_cast<float>(texel) * at.zoom; };
        const float left = on_x(s->x), top = on_y(s->y), right = on_x(s->x + s->w), bottom = on_y(s->y + s->h);
        const auto near = [&](float v, float edge, Side side) { return std::abs(v - edge) <= grip ? static_cast<int>(side) : 0; };
        const bool across = x >= left - grip && x <= right + grip, along = y >= top - grip && y <= bottom + grip;
        const int edges = (along ? near(x, left, kLeft) | near(x, right, kRight) : 0) | (across ? near(y, top, kTop) | near(y, bottom, kBottom) : 0);
        if (!s->slice.none() && across && along) {
            const int lines = near(x, on_x(s->x + s->slice.left), kLeft) | near(y, on_y(s->y + s->slice.top), kTop) | near(x, on_x(s->x + s->w - s->slice.right), kRight) |
                              near(y, on_y(s->y + s->h - s->slice.bottom), kBottom);
            if (lines != 0 && edges == 0) return take(What::slice, *s, lines & -lines);  // one of them
        }
        if (edges != 0) return take(What::resize, *s, edges);
        if (x > left && x < right && y > top && y < bottom) return take(What::move, *s);
    }
    const std::vector<Sprite>& all = draft.sheet().sprites;
    const auto hit = std::find_if(all.rbegin(), all.rend(), [&](const Sprite& s) { return from_x_ >= s.x && from_y_ >= s.y && from_x_ < s.x + s.w && from_y_ < s.y + s.h; });
    if (hit != all.rend()) {
        draft.select(hit->name);
        return take(What::move, *hit);
    }
    if (at.inside(from_x_, from_y_)) {
        draft.add_sprite(from_x_, from_y_, 1, 1, "canvas:create");
        return take(What::create, *draft.selected_sprite());
    }
    draft.select("");
    what_ = What::pan;
}

void SheetDrag::to(SheetDraft& draft, const SheetPlace& at, float x, float y) const {
    if (what_ == What::none || what_ == What::pan || draft.selected_sprite() == nullptr) return;
    const int tx = at.texel_x(x), ty = at.texel_y(y), dx = tx - from_x_, dy = ty - from_y_;
    const auto moves = [&](Side side) { return (sides_ & side) != 0; };
    Sprite s = was_;
    if (what_ == What::create) {
        s.x = within(std::min(from_x_, tx), 0, at.width - 1);
        s.y = within(std::min(from_y_, ty), 0, at.height - 1);
        s.w = within(std::max(from_x_, tx), 0, at.width - 1) - s.x + 1;
        s.h = within(std::max(from_y_, ty), 0, at.height - 1) - s.y + 1;
    } else if (what_ == What::move) {
        s.x = within(s.x + dx, 0, std::max(0, at.width - s.w));
        s.y = within(s.y + dy, 0, std::max(0, at.height - s.h));
        for (author::SheetFrame& f : s.frames) {
            f.x += s.x - was_.x;
            f.y += s.y - was_.y;
        }
    } else if (what_ == What::resize) {
        int left = s.x, top = s.y, right = s.x + s.w, bottom = s.y + s.h;
        if (moves(kLeft)) left = within(left + dx, 0, right - 1);
        if (moves(kRight)) right = within(right + dx, left + 1, at.width);
        if (moves(kTop)) top = within(top + dy, 0, bottom - 1);
        if (moves(kBottom)) bottom = within(bottom + dy, top + 1, at.height);
        s.x = left, s.y = top, s.w = right - left, s.h = bottom - top;
    } else {
        author::SheetSlice& l = s.slice;
        if (moves(kLeft)) l.left = within(l.left + dx, 0, s.w - l.right);
        else if (moves(kTop)) l.top = within(l.top + dy, 0, s.h - l.bottom);
        else if (moves(kRight)) l.right = within(l.right - dx, 0, s.w - l.left);
        else l.bottom = within(l.bottom - dy, 0, s.h - l.top);
    }
    constexpr const char* kSteps[] = {"", "canvas:create", "canvas:move", "canvas:resize", "canvas:slice"};
    draft.set_sprite(draft.selected(), s, kSteps[static_cast<int>(what_)]);
}

void SheetDrag::end(SheetDraft& draft, const SheetPlace& at, float x, float y) {
    if (what_ == What::create && at.texel_x(x) == from_x_ && at.texel_y(y) == from_y_) {
        draft.undo();
        draft.select("");
    }
    what_ = What::none;
    draft.end_interaction();
}

std::vector<ui::Patch> sprite_preview(const Sprite& s, const ui::Rect& to, float scale, double seconds) {
    ui::Sprite as;
    as.w = s.w;
    as.h = s.h;
    as.logical_width = s.logical_width;
    as.logical_height = s.logical_height;
    as.pivot_x = s.pivot_x;
    as.pivot_y = s.pivot_y;
    as.slice = {s.slice.left, s.slice.top, s.slice.right, s.slice.bottom};
    as.edges = static_cast<ui::SpriteFill>(s.edges);
    as.center = static_cast<ui::SpriteFill>(s.center);
    int x = s.x, y = s.y;
    if (s.frames.size() > 1) {
        for (const author::SheetFrame& f : s.frames) as.frames.push_back({f.x, f.y, f.duration});
        as.loop = s.loop == ui::Loop::kOnce ? ui::SpriteLoop::kOnce : s.loop == ui::Loop::kLoop ? ui::SpriteLoop::kLoop : ui::SpriteLoop::kPingPong;
        const ui::SpriteFrame& now = as.frames[ui::frame_at(as.frames, as.loop, seconds).index];
        x = now.x;
        y = now.y;
    }
    ui::ImageScale mode = s.scale ? static_cast<ui::ImageScale>(*s.scale) : s.slice.none() ? ui::ImageScale::kStretch : ui::ImageScale::kNineSlice;
    if (mode == ui::ImageScale::kNineSlice && !author::slice_problem(s).empty()) mode = ui::ImageScale::kStretch;
    const auto k = [&](double logical, int texels) { return static_cast<float>(logical * static_cast<double>(scale) / texels); };
    return ui::lay_out_sprite(as, x, y, mode, to, k(as.layout_width(), s.w), k(as.layout_height(), s.h), s.sampling != ui::SheetSampling::kLinear);
}

}  // namespace mason::editor::uidoc
