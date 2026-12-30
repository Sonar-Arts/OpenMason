// What the editor draws over a document in design, in pixels of the screen: outlines and names, handles, the room around and in what is chosen,
// how a container places what it holds, how far one with a position of its own is from its parent, and what a drag will do.
#include "app/uidoc/canvas_view.hpp"
#include "app/uidoc/glyphs.hpp"
#include "app/uidoc/panel_widgets.hpp"

#include <algorithm>
#include <cmath>

namespace mason::editor::uiwork {

namespace {

constexpr float kHandle = 7, kRuler = 18;

// Left, top, right and bottom of "margin", "padding" or "border", in device pixels. Only numbers.
std::array<float, 4> edges(const ui::ComputedStyle& style, const std::string& of, float scale) {
    std::array<float, 4> out{};
    constexpr const char* sides[] = {"left", "top", "right", "bottom"};
    for (std::size_t i = 0; i < 4; i++) out[i] = static_cast<float>(style.number(of + "-" + sides[i] + (of == "border" ? "-width" : ""), 0)) * scale;
    return out;
}

// Between two boxes, one in the other.
void ring(ImDrawList& dl, ImVec2 from, ImVec2 to, ImVec2 inner_from, ImVec2 inner_to, ImU32 color) {
    if (inner_from.y > from.y) dl.AddRectFilled(from, {to.x, inner_from.y}, color);
    if (to.y > inner_to.y) dl.AddRectFilled({from.x, inner_to.y}, to, color);
    if (inner_from.x > from.x) dl.AddRectFilled({from.x, inner_from.y}, {inner_from.x, inner_to.y}, color);
    if (to.x > inner_to.x) dl.AddRectFilled({inner_to.x, inner_from.y}, {to.x, inner_to.y}, color);
}

}  // namespace

void CanvasView::draw_overlays(const Now& n, Screen& ui) const {
    const ImU32 accent = widgets::accent(1);
    if (s_.show_bounds) {
        for (const std::string& id : ids(n.doc.root())) {
            const Element el = ui.find(id);
            if (!el || n.view.hidden.contains(id)) continue;
            const ui::Rect r = el.rect();
            if (r.empty()) continue;
            const ImVec2 from = screen(n, r.x, r.y), to = screen(n, r.right(), r.bottom());
            glyphs::dashed(&n.dl, from.x, from.y, to.x, from.y, glyphs::with_alpha(accent, 0.18f), 1, 3, 3);
            glyphs::dashed(&n.dl, from.x, from.y, from.x, to.y, glyphs::with_alpha(accent, 0.18f), 1, 3, 3);
        }
    }
    const std::string primary = n.doc.primary();
    if (const Element el = primary.empty() ? Element() : ui.find(primary)) {
        if (s_.show_spacing) draw_spacing(n, el);
        if (s_.show_flex) draw_flex(n, el);
        if (s_.is_absolute(primary)) draw_anchors(n, el);
    }
    if (!s_.hovered.empty() && !n.doc.selected(s_.hovered)) {
        const Element el = ui.find(s_.hovered);
        if (el && !el.rect().empty()) {
            const ui::Rect r = el.rect();
            n.dl.AddRect(screen(n, r.x, r.y), screen(n, r.right(), r.bottom()), glyphs::with_alpha(accent, 0.75f), 0, 1.f);
            draw_tag(n, ui, el, false);
        }
    }
    draw_selection(n, ui);
    draw_drag(n, ui);
}

void CanvasView::draw_selection(const Now& n, Screen& ui) const {
    const ImU32 accent = widgets::accent(1);
    std::optional<Box> all;
    for (const std::string& key : n.doc.selection()) {
        const Element el = ui.find(key);
        if (!el) continue;
        const ui::Rect r = el.rect();
        const ImVec2 from = screen(n, r.x, r.y), to = screen(n, r.right(), r.bottom());
        const ImU32 color = is_inner(key) ? glyphs::type_color("Instance", 1) : accent;
        n.dl.AddRect({from.x - 1, from.y - 1}, {to.x + 1, to.y + 1}, glyphs::with_alpha(color, 0.35f), 0, 4.f);
        n.dl.AddRect(from, to, color, 0, 1.5f);
        all = all ? Box::of(r).united(*all) : Box::of(r);
    }
    if (n.doc.selection().size() > 1 && all) {
        const ImVec2 from = screen(n, all->l, all->t), to = screen(n, all->r, all->b);
        glyphs::dashed_rect(&n.dl, from.x - 4, from.y - 4, to.x + 4, to.y + 4, glyphs::with_alpha(accent, 0.8f), 1);
    }
    const std::string primary = n.doc.primary();
    const Element el = n.doc.selection().size() == 1 ? ui.find(primary) : Element();
    if (!el) return;
    draw_tag(n, ui, el, true);
    if (is_inner(primary) || primary == n.doc.root().id || n.view.locked.contains(primary)) return;
    const ui::Rect r = el.rect();
    const ImVec2 from = screen(n, r.x, r.y), to = screen(n, r.right(), r.bottom());
    for (const ResizeHandle h : kHandles) {
        if ((h.dx == 0 && to.x - from.x < 3 * kHandle) || (h.dy == 0 && to.y - from.y < 3 * kHandle)) continue;
        const Box b{from.x, from.y, to.x, to.y};
        const float x = h.x(b), y = h.y(b), s = kHandle / 2 + 0.5f;
        n.dl.AddRectFilled({x - s, y - s}, {x + s, y + s}, glyphs::rgba(1, 1, 1, 1));
        n.dl.AddRect({x - s, y - s}, {x + s, y + s}, accent, 0, 1.4f);
    }
}

void CanvasView::draw_drag(const Now& n, Screen& ui) const {
    const ImU32 accent = widgets::accent(1), guide = glyphs::rgba(0.95f, 0.25f, 0.65f, 1);
    for (const Guide& g : guides_) {
        if (g.vertical) {
            const float x = n.at.to_screen_x(g.at);
            n.dl.AddLine({x, n.at.to_screen_y(g.from) - 6}, {x, n.at.to_screen_y(g.to) + 6}, guide, 1);
        } else {
            const float y = n.at.to_screen_y(g.at);
            n.dl.AddLine({n.at.to_screen_x(g.from) - 6, y}, {n.at.to_screen_x(g.to) + 6, y}, guide, 1);
        }
    }
    if (!moved_) return;
    if (drag_ == Drag::move_in_flow && drop_ && !held_.empty()) {
        draw_drop(n, ui, *drop_);
        for (const Held& h : held_) n.dl.AddRectFilled(screen(n, h.box.l, h.box.t), screen(n, h.box.r, h.box.b), glyphs::with_alpha(accent, 0.12f));
    }
    if (drag_ == Drag::marquee) {
        const Box b = Box::spanning(pressed_at_.x, pressed_at_.y, n.mouse.x, n.mouse.y);
        n.dl.AddRectFilled({b.l, b.t}, {b.r, b.b}, glyphs::with_alpha(accent, 0.10f));
        n.dl.AddRect({b.l, b.t}, {b.r, b.b}, glyphs::with_alpha(accent, 0.8f), 0, 1.f);
    }
}

void CanvasView::draw_drop(const Now& n, Screen& ui, const Drop& drop) const {
    const ImU32 accent = widgets::accent(1);
    if (const Element container = ui.find(drop.container)) {
        const ui::Rect r = container.rect();
        const ImVec2 from = screen(n, r.x, r.y), to = screen(n, r.right(), r.bottom());
        n.dl.AddRectFilled(from, to, glyphs::with_alpha(accent, 0.07f));
        n.dl.AddRect(from, to, glyphs::with_alpha(accent, 0.6f), 0, 1.f);
    }
    const ImVec2 from = screen(n, drop.x0, drop.y0), to = screen(n, drop.x1, drop.y1);
    n.dl.AddLine(from, to, accent, 3);
    n.dl.AddCircleFilled(from, 4, accent);
    n.dl.AddCircleFilled(to, 4, accent);
}

void CanvasView::draw_size(const Now& n, const Box& box) const {
    const std::string label = std::to_string(whole(box.width() / n.view.scale())) + " x " + std::to_string(whole(box.height() / n.view.scale()));
    const float width = ImGui::CalcTextSize(label.c_str()).x;
    const ImVec2 at{(n.at.to_screen_x(box.l) + n.at.to_screen_x(box.r)) / 2 - width / 2 - 6, n.at.to_screen_y(box.b) + 8};
    n.dl.AddRectFilled(at, {at.x + width + 12, at.y + ImGui::GetTextLineHeight() + 4}, widgets::accent(0.95f), 4);
    n.dl.AddText({at.x + 6, at.y + 2}, widgets::on_accent(), label.c_str());
}

// Its glyph, its name or id and its type, above it.
void CanvasView::draw_tag(const Now& n, Screen& ui, const Element& el, bool selected) const {
    std::string kind = el.type();
    if (const ui::Node* const node = kind == kInstance ? ui.node(el) : nullptr; node != nullptr && node->instance) {
        kind = node->instance->component.substr(node->instance->component.rfind('/') + 1);
    }
    const std::string label = el.label() + "  " + kind;
    const ui::Rect r = el.rect();
    const float h = ImGui::GetTextLineHeight() + 4, w = ImGui::CalcTextSize(label.c_str()).x + h + 8;
    ImVec2 at = screen(n, r.x, r.y);
    at.y -= h + 3;
    if (at.y < ImGui::GetWindowPos().y + kRuler + 4) at.y = n.at.to_screen_y(r.bottom()) + 3;
    const ImU32 back = !selected ? glyphs::rgba(0.12f, 0.13f, 0.15f, 0.9f) : is_inner(el.key()) ? glyphs::type_color("Instance", 0.95f) : widgets::accent(0.95f);
    const ImU32 ink = selected ? widgets::on_accent() : glyphs::rgba(0.95f, 0.95f, 0.96f, 1);
    n.dl.AddRectFilled(at, {at.x + w, at.y + h}, back, 3);
    glyphs::widget(&n.dl, el.type(), at.x + 3, at.y + 2, h - 4, ink);
    n.dl.AddText({at.x + h + 2, at.y + 2}, ink, label.c_str());
}

void CanvasView::draw_spacing(const Now& n, const Element& el) const {
    const ui::ComputedStyle style = el.style();
    const ui::Rect r = el.rect();
    const auto [ml, mt, mr, mb] = edges(style, "margin", n.view.scale());
    const auto [pl, pt, pr, pb] = edges(style, "padding", n.view.scale());
    const auto [bl, bt, br, bb] = edges(style, "border", n.view.scale());
    ring(n.dl, screen(n, r.x - ml, r.y - mt), screen(n, r.right() + mr, r.bottom() + mb), screen(n, r.x, r.y), screen(n, r.right(), r.bottom()),
         glyphs::rgba(0.96f, 0.62f, 0.26f, 0.22f));
    ring(n.dl, screen(n, r.x + bl, r.y + bt), screen(n, r.right() - br, r.bottom() - bb), screen(n, r.x + bl + pl, r.y + bt + pt),
         screen(n, r.right() - br - pr, r.bottom() - bb - pb), glyphs::rgba(0.40f, 0.80f, 0.45f, 0.22f));
}

void CanvasView::draw_flex(const Now& n, const Element& el) const {
    std::vector<Element> inside = el.children();
    const ui::Node* const node = s_.node(el.key());
    if (inside.empty() || (node != nullptr && !accepts_children(node->type))) return;
    const std::string direction(el.style().keyword("flex-direction", "column"));
    const bool row = direction.starts_with("row"), reverse = direction.ends_with("reverse");
    const ImU32 color = glyphs::rgba(0.62f, 0.45f, 0.95f, 1), gap = glyphs::with_alpha(color, 0.45f);
    if (reverse) std::ranges::reverse(inside);
    std::optional<ui::Rect> before;
    for (const Element& c : inside) {
        const ui::Rect r = c.rect();
        if (r.empty() || c.style().is("position", "absolute")) continue;
        const ImVec2 from = screen(n, r.x, r.y), to = screen(n, r.right(), r.bottom());
        glyphs::dashed_rect(&n.dl, from.x, from.y, to.x, to.y, glyphs::with_alpha(color, 0.55f), 1);
        if (before && row && r.x > before->right() + 0.5f) {
            float top = std::max(before->y, r.y), bottom = std::min(before->bottom(), r.bottom());
            if (bottom <= top) top = std::min(before->y, r.y), bottom = std::max(before->bottom(), r.bottom());
            const ImVec2 a = screen(n, before->right(), top), b = screen(n, r.x, bottom);
            glyphs::hatch(&n.dl, a.x, a.y, b.x, b.y, gap, 5);
        } else if (before && !row && r.y > before->bottom() + 0.5f) {
            const ImVec2 a = screen(n, std::min(before->x, r.x), before->bottom()), b = screen(n, std::max(before->right(), r.right()), r.y);
            glyphs::hatch(&n.dl, a.x, a.y, b.x, b.y, gap, 5);
        }
        before = r;
    }
    // Which way it goes, along its first edge.
    const ui::Rect r = el.rect();
    const ImVec2 from = screen(n, r.x, r.y), to = screen(n, r.right(), r.bottom());
    const float y = from.y + 7, x = from.x + 7, wide = std::min(80.f, to.x - from.x - 12), high = std::min(80.f, to.y - from.y - 12);
    if (row && reverse) glyphs::arrow(&n.dl, to.x - 6, y, std::max(from.x + 6, to.x - 6 - wide), y, color, 2, 12);
    else if (row) glyphs::arrow(&n.dl, from.x + 6, y, std::min(to.x - 6, from.x + 6 + wide), y, color, 2, 12);
    else if (reverse) glyphs::arrow(&n.dl, x, to.y - 6, x, std::max(from.y + 6, to.y - 6 - high), color, 2, 12);
    else glyphs::arrow(&n.dl, x, from.y + 6, x, std::min(to.y - 6, from.y + 6 + high), color, 2, 12);
}

void CanvasView::draw_anchors(const Now& n, const Element& el) const {
    const Element parent = el.parent();
    if (!parent) return;
    const ImU32 color = glyphs::rgba(0.30f, 0.78f, 0.86f, 1);
    const ui::ComputedStyle style = el.style();
    const ui::Rect r = el.rect(), p = parent.rect();
    const float cx = r.x + r.width / 2, cy = r.y + r.height / 2;
    struct Side {
        const char* name;
        float x, y, parent_x, parent_y;
    };
    for (const Side& s : {Side{"left", r.x, cy, p.x, cy}, Side{"top", cx, r.y, cx, p.y}, Side{"right", r.right(), cy, p.right(), cy}, Side{"bottom", cx, r.bottom(), cx, p.bottom()}}) {
        if (style.get(s.name) == nullptr || style.is(s.name, "auto")) continue;
        const ImVec2 from = screen(n, s.parent_x, s.parent_y), to = screen(n, s.x, s.y);
        glyphs::dashed(&n.dl, from.x, from.y, to.x, to.y, color, 1.2f, 5, 3);
        n.dl.AddCircleFilled(from, 3, color);
        const std::string label = std::to_string(whole(std::max(std::abs(s.x - s.parent_x), std::abs(s.y - s.parent_y)) / n.view.scale()));
        const float width = ImGui::CalcTextSize(label.c_str()).x;
        const ImVec2 at{(from.x + to.x) / 2 - width / 2, (from.y + to.y) / 2 - ImGui::GetTextLineHeight() - 2};
        n.dl.AddRectFilled({at.x - 3, at.y}, {at.x + width + 3, at.y + ImGui::GetTextLineHeight()}, glyphs::rgba(0.10f, 0.11f, 0.13f, 0.85f), 3);
        n.dl.AddText(at, color, label.c_str());
    }
}

}  // namespace mason::editor::uiwork
