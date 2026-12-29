// The mouse on the canvas in design: choosing, moving, resizing, and what the palette drops. A drag is one step of the document, however
// often it changed it: its commands have the same merge key until end_interaction().
#include "app/uidoc/canvas_view.hpp"
#include "app/uidoc/context_menus.hpp"
#include "app/uidoc/drag_payloads.hpp"
#include "uidoc/palette.hpp"

#include <algorithm>
#include <cmath>

namespace mason::editor::uiwork {

namespace {

constexpr float kHandle = 7, kDragBegins = 4;  // pixels of the screen
constexpr const char* kMenu = "##uiCanvasMenu";

ImGuiMouseCursor cursor_for(ResizeHandle h) {
    if (h.dx == 0) return ImGuiMouseCursor_ResizeNS;
    if (h.dy == 0) return ImGuiMouseCursor_ResizeEW;
    return h.dx == h.dy ? ImGuiMouseCursor_ResizeNWSE : ImGuiMouseCursor_ResizeNESW;
}

float sign(float v) { return v > 0 ? 1.f : v < 0 ? -1.f : 0.f; }

}  // namespace

std::string CanvasView::pick(const Now& n, Screen& ui, bool deep) const {
    const Element el = ui.hit_design(n.at.to_frame_x(n.mouse.x), n.at.to_frame_y(n.mouse.y),
                                     [&](const Element& e) { return !n.view.locked.contains(e.key()) && !n.view.hidden.contains(e.key()); });
    if (!el) return "";
    if (deep) return el.key();
    // Whoever is inside a component already stays there.
    const std::string primary = n.doc.primary();
    if (is_inner(primary) && el.key().starts_with(primary.substr(0, primary.find('/') + 1))) return el.key();
    return std::string(head_of(el.key()));
}

std::optional<ResizeHandle> CanvasView::handle_under(const Now& n, Screen& ui) const {
    const std::string key = n.doc.primary();
    if (n.doc.selection().size() != 1 || is_inner(key) || key == n.doc.root().id || n.view.locked.contains(key)) return std::nullopt;
    const Element el = ui.find(key);
    if (!el) return std::nullopt;
    const ui::Rect r = el.rect();
    const ImVec2 from = screen(n, r.x, r.y), to = screen(n, r.right(), r.bottom());
    return handle_at({from.x, from.y, to.x, to.y}, n.mouse.x, n.mouse.y, kHandle);
}

bool CanvasView::is_held(std::string_view key) const { return std::ranges::contains(held_, key, &Held::key); }

void CanvasView::design(const Now& n, Screen& ui) {
    const std::string hit = n.hovered ? pick(n, ui, false) : "";
    if (drag_ == Drag::none && !hit.empty()) s_.hover(hit);
    if (n.hovered && drag_ == Drag::none) {
        if (const std::optional<ResizeHandle> h = handle_under(n, ui)) ImGui::SetMouseCursor(cursor_for(*h));
        else if (!hit.empty() && n.doc.selected(hit) && hit != n.doc.root().id) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
    }
    if (n.hovered && ImGui::IsMouseDoubleClicked(0) && drag_ == Drag::none) {
        if (const std::string inner = pick(n, ui, true); !inner.empty()) n.doc.select({inner});
        return;
    }
    if (n.hovered && ImGui::IsMouseClicked(0) && !ImGui::IsKeyDown(ImGuiKey_Space) && !press(n, ui, hit)) return;

    if (drag_ != Drag::none) {
        if (ImGui::IsMouseDown(0)) {
            const float dx = n.mouse.x - pressed_at_.x, dy = n.mouse.y - pressed_at_.y;
            if (!moved_ && std::hypot(dx, dy) >= kDragBegins) {
                moved_ = true;
                begin_drag(n, ui);
            }
            if (moved_) update_drag(n, ui, dx / n.at.zoom(), dy / n.at.zoom());
            if (ImGui::IsKeyPressed(ImGuiKey_Escape)) cancel_drag(n);
        } else {
            end_drag(n);
        }
    }

    if (n.hovered && ImGui::IsMouseReleased(1) && !right_drag_) ImGui::OpenPopup(kMenu);
    if (ImGui::BeginPopup(kMenu)) {
        element_menu(s_);
        ImGui::EndPopup();
    }
}

bool CanvasView::press(const Now& n, Screen& ui, const std::string& hit) {
    const bool add = ImGui::GetIO().KeyCtrl || ImGui::GetIO().KeyShift;
    const std::string& root = n.doc.root().id;
    pressed_at_ = n.mouse;
    moved_ = edited_ = false;
    if (const std::optional<ResizeHandle> h = handle_under(n, ui)) {
        handle_ = *h;
        pressed_ = n.doc.primary();
        held_ = {{pressed_, Box::of(ui.find(pressed_).rect()), s_.offsets(pressed_)}};
        drag_ = Drag::resize;
        return false;
    }
    pressed_ = hit;
    marquee_base_.clear();
    if (hit.empty() || (hit == root && !n.doc.selected(root))) {
        if (add) marquee_base_ = n.doc.selection();
        else n.doc.select(hit.empty() ? Keys() : Keys{hit});
        drag_ = Drag::marquee;
        return false;
    }
    if (add) {
        n.doc.toggle(hit);
        drag_ = Drag::none;
        return false;
    }
    if (!n.doc.selected(hit)) n.doc.select({hit});
    drag_ = hit == root ? Drag::marquee : Drag::move;
    return true;
}

void CanvasView::begin_drag(const Now& n, Screen& ui) {
    revision_at_start_ = n.doc.revision();
    if (drag_ != Drag::move) return;
    Keys keys = document_nodes(n.doc.selection());
    std::erase(keys, n.doc.root().id);
    held_.clear();
    if (keys.empty()) {  // what is inside a component is moved in the component
        drag_ = Drag::none;
        return;
    }
    // Those with a position of their own follow the mouse; as soon as one is placed by its container, all go to another place in the tree.
    const bool absolute = std::ranges::all_of(keys, [&](const std::string& key) { return s_.is_absolute(key); });
    if (!absolute) drag_ = Drag::move_in_flow;
    for (const std::string& key : keys) {
        const Element el = ui.find(key);
        if (!el || (absolute && n.view.locked.contains(key))) continue;
        held_.push_back({key, Box::of(el.rect()), absolute ? s_.offsets(key) : ImVec2()});
    }
}

void CanvasView::update_drag(const Now& n, Screen& ui, float dx, float dy) {
    const SnapSettings snap = ImGui::GetIO().KeyAlt ? SnapSettings() : SnapSettings{s_.snap_edges, s_.snap_grid, static_cast<float>(s_.grid_step) * n.view.scale(), 6 / n.at.zoom()};
    switch (drag_) {
        case Drag::marquee: return drag_marquee(n, ui);
        case Drag::move: return drag_elements(n, ui, dx, dy, snap);
        case Drag::move_in_flow: {
            Names moving;
            for (const Held& h : held_) moving.insert(h.key);
            drop_ = drop_at(elements(ui), n.doc.root(), n.at.to_frame_x(n.mouse.x), n.at.to_frame_y(n.mouse.y), moving);
            return;
        }
        case Drag::resize: return drag_handle(n, ui, dx, dy, snap);
        case Drag::none: return;
    }
}

void CanvasView::drag_marquee(const Now& n, Screen& ui) {
    const Box frame = Box::spanning(n.at.to_frame_x(pressed_at_.x), n.at.to_frame_y(pressed_at_.y), n.at.to_frame_x(n.mouse.x), n.at.to_frame_y(n.mouse.y));
    Keys keys = marquee_base_;
    for (const std::string& id : ids(n.doc.root())) {
        const Element el = ui.find(id);
        if (!el || id == n.doc.root().id || n.view.locked.contains(id) || n.view.hidden.contains(id)) continue;
        const Box b = Box::of(el.rect());
        if (frame.contains(b.l, b.t) && frame.contains(b.r, b.b) && !std::ranges::contains(keys, id)) keys.push_back(id);
    }
    n.doc.select(std::move(keys));
}

void CanvasView::drag_elements(const Now& n, Screen& ui, float dx, float dy, const SnapSettings& snap) {
    if (held_.empty()) return;
    Box all = held_.front().box;
    Names moving;
    for (const Held& h : held_) {
        all = h.box.united(all);
        moving.insert(h.key);
    }
    Snapped to = snap_move(all, dx, dy, snap_targets(ui, moving), snap);
    guides_ = std::move(to.guides);
    std::vector<Command> steps;
    for (const Held& h : held_) steps.push_back(set_style({h.key}, move_style(h.offset.x, h.offset.y, to.dx, to.dy, n.view.scale()), "Move"));
    Command move = compound(held_.size() == 1 ? "Move " + held_.front().key : "Move " + std::to_string(held_.size()) + " elements", std::move(steps));
    move.merge_key = "drag:move";
    edited_ |= s_.run(move);
}

void CanvasView::drag_handle(const Now& n, Screen& ui, float dx, float dy, const SnapSettings& snap) {
    const Held& held = held_.front();
    if (ImGui::GetIO().KeyShift && handle_.dx != 0 && handle_.dy != 0 && held.box.height() > 0) {  // keeps its proportions
        const float aspect = held.box.width() / held.box.height();
        if (std::abs(dx) > std::abs(dy) * aspect) dy = static_cast<float>(handle_.dy) * std::abs(dx) / aspect * sign(static_cast<float>(handle_.dx) * dx);
        else dx = static_cast<float>(handle_.dx) * std::abs(dy) * aspect * sign(static_cast<float>(handle_.dy) * dy);
    }
    Snapped to = snap_resize(held.box, handle_, dx, dy, snap_targets(ui, {held.key}), snap);
    guides_ = std::move(to.guides);
    const Box end = resized(held.box, handle_, to.dx, to.dy);
    edited_ |= s_.run(set_style({held.key}, resize_style(held.box, end, handle_, n.view.scale(), s_.is_absolute(held.key), held.offset.x, held.offset.y), "Resize " + held.key));
    draw_size(n, end);
}

std::vector<Box> CanvasView::snap_targets(Screen& ui, const Names& moving) const {
    std::vector<Box> out;
    const Element el = ui.find(*moving.begin()), parent = el ? el.parent() : Element();
    if (!parent) return out;
    out.push_back(Box::of(parent.rect()));
    for (const Element& other : parent.children()) {
        if (!moving.contains(other.key()) && !other.rect().empty()) out.push_back(Box::of(other.rect()));
    }
    return out;
}

void CanvasView::end_drag(const Now& n) {
    if (drag_ == Drag::move_in_flow && moved_ && drop_ && !held_.empty()) {
        Keys keys;
        for (const Held& h : held_) keys.push_back(h.key);
        s_.run(move_nodes(keys, drop_->place));
    }
    // A click on one of several that are chosen leaves only that.
    if (drag_ == Drag::move && !moved_ && !pressed_.empty() && !ImGui::GetIO().KeyCtrl && !ImGui::GetIO().KeyShift) n.doc.select({pressed_});
    reset_drag(n);
}

void CanvasView::cancel_drag(const Now& n) {
    if (edited_ && n.doc.revision() != revision_at_start_) n.doc.steps().undo();  // one that came back to its start made no step
    reset_drag(n);
}

void CanvasView::reset_drag(const Now& n) {
    drag_ = Drag::none;
    moved_ = edited_ = false;
    guides_.clear();
    drop_.reset();
    held_.clear();
    n.doc.end_interaction();
}

// --- From the palette ------------------------------------------------------------------------------------------

CanvasElements CanvasView::elements(Screen& ui) const {
    return {.root = ui.root().key(),
            .hit = [&ui](float x, float y) {
                const Element el = ui.hit_design(x, y, [](const Element&) { return true; });
                return el ? el.key() : std::string();
            },
            .find = [&ui](const std::string& key) -> std::optional<CanvasElement> {
                const Element el = ui.find(key);
                if (!el) return std::nullopt;
                const ui::ComputedStyle style = el.style();
                const Element parent = el.parent();
                return CanvasElement{parent ? parent.key() : "", el.rect(), std::string(style.keyword("flex-direction", "column")), style.is("position", "absolute")};
            }};
}

void CanvasView::drop_from_palette(const Now& n, Screen& ui) {
    if (!ImGui::BeginDragDropTarget()) return;
    if (const std::optional<Dropped> item = accept_drag_text(kPalettePayload, ImGuiDragDropFlags_AcceptBeforeDelivery | ImGuiDragDropFlags_AcceptNoDrawDefaultRect)) {
        const std::optional<Drop> drop = drop_at(elements(ui), n.doc.root(), n.at.to_frame_x(n.mouse.x), n.at.to_frame_y(n.mouse.y), {});
        if (drop) {
            draw_drop(n, ui, *drop);
            if (item->delivered) s_.run(place_palette_item(item->text, s_.project, drop->place));
        }
    }
    ImGui::EndDragDropTarget();
}

}  // namespace mason::editor::uiwork
