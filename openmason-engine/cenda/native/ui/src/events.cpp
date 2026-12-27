// Events and their way through the tree, and what an element allows.
#include "input.hpp"

#include <algorithm>
#include <stdexcept>

namespace mason::ui {

namespace {

template <typename Enum, std::size_t N>
std::string_view pick_name(const std::array<std::string_view, N>& names, Enum e) { return names[static_cast<std::size_t>(e)]; }

bool bubbles(EventType t) {
    switch (t) {
        case EventType::kPointerEnter: case EventType::kPointerLeave: case EventType::kFocus: case EventType::kBlur:
        case EventType::kDragEnter: case EventType::kDragLeave: case EventType::kDragEnd: case EventType::kDismiss: return false;
        default: return true;
    }
}

}  // namespace

std::string_view name(EventType t) {
    static constexpr std::array<std::string_view, kEventTypes> kNames{"pointer-down", "pointer-up", "pointer-move", "pointer-enter",
        "pointer-leave", "pointer-cancel", "click", "wheel", "key-down", "key-up", "text-input", "composition", "navigate", "submit", "cancel",
        "focus-in", "focus-out", "focus", "blur", "change", "commit", "drag-start", "drag-enter", "drag-leave", "drag-over", "drag-drop",
        "drag-end", "dismiss"};
    return pick_name(kNames, t);
}

std::string_view name(Phase p) {
    static constexpr std::array<std::string_view, 4> kNames{"none", "trickle_down", "at_target", "bubble_up"};
    return pick_name(kNames, p);
}

std::string_view name(Device d) {
    static constexpr std::array<std::string_view, 4> kNames{"mouse", "keyboard", "gamepad", "program"};
    return pick_name(kNames, d);
}

std::string_view name(Action a) {
    static constexpr std::array<std::string_view, kActions> kNames{"ui.navigate.up", "ui.navigate.down", "ui.navigate.left",
        "ui.navigate.right", "ui.next", "ui.previous", "ui.submit", "ui.cancel", "ui.page.up", "ui.page.down"};
    return pick_name(kNames, a);
}

std::string_view name(CancelReason r) {
    static constexpr std::array<std::string_view, 8> kNames{"escape", "source_removed", "target_removed", "rejected", "disconnect",
        "window_focus_lost", "screen_closed", "program"};
    return pick_name(kNames, r);
}

std::string_view name(DismissReason r) {
    static constexpr std::array<std::string_view, 6> kNames{"outside_pointer", "cancel", "focus_left", "hidden", "interaction_cancelled", "program"};
    return pick_name(kNames, r);
}

// --- Events ----------------------------------------------------------------------------------------------------------

void Event::start_drag(Value with) {
    if (type != EventType::kDragStart) throw std::logic_error("setPayload is only valid on DRAG_START");
    payload = std::move(with);
    stop();
}

void Event::accept_drop() {
    if (type != EventType::kDragOver) throw std::logic_error("acceptDrop is only valid on DRAG_OVER");
    if (drag != nullptr) drag->acceptor = current->shared_from_this();
    stop();
}

std::pair<float, float> Event::local() const {
    const Element* e = current != nullptr ? current : target.get();
    if (e == nullptr) return {x, y};
    Transform to_viewport = Transform::translate(e->rect.x, e->rect.y);
    if (e->transform) to_viewport = e->transform->then(to_viewport);
    if (const auto outer = e->ancestor_transform()) to_viewport = outer->then(to_viewport);
    const auto inverse = to_viewport.inverse();
    if (!inverse) return {NAN, NAN};
    return {inverse->map_x(x, y), inverse->map_y(x, y)};
}

int Events::on(const Element& e, EventType type, Handler handler, bool trickle_down) {
    if (e.removed) return 0;
    add(e, {next_id_, type, trickle_down, std::move(handler)});
    return next_id_++;
}

void Events::on_as(int id, const Element& e, EventType type, Handler handler, bool trickle_down) {
    if (e.removed) return;
    const auto it = handlers_.find(e.key);
    if (it != handlers_.end() && std::ranges::any_of(*it->second, [&](const Entry& h) { return h.id == id && h.type == type && h.trickle_down == trickle_down; })) return;
    add(e, {id, type, trickle_down, std::move(handler)});
}

void Events::off(const std::string& key, int id) {
    drop(key, [id](const Entry& h) { return h.id == id; });
}

void Events::off_as(int id, const std::string& key, EventType type, bool trickle_down) {
    drop(key, [=](const Entry& h) { return h.id == id && h.type == type && h.trickle_down == trickle_down; });
}

void Events::add(const Element& e, Entry entry) {
    auto& entries = handlers_[e.key];
    Entries next = entries == nullptr ? Entries() : *entries;
    next.push_back(std::move(entry));
    entries = std::make_shared<const Entries>(std::move(next));
}

void Events::drop(const std::string& key, const std::function<bool(const Entry&)>& which) {
    const auto it = handlers_.find(key);
    if (it == handlers_.end()) return;
    Entries next = *it->second;
    std::erase_if(next, which);
    if (next.empty()) handlers_.erase(it);
    else it->second = std::make_shared<const Entries>(std::move(next));
}

void Events::dispatch(Event& e, const ElementPtr& target) {
    e.time = now;
    e.target = target;
    if (target == nullptr || target->removed) return;
    std::vector<ElementPtr> path;
    for (Element* p = target.get(); p != nullptr; p = p->parent_element()) path.push_back(p->shared_from_this());
    for (std::size_t i = path.size() - 1; i > 0 && !e.stopped; i--) invoke(e, *path[i], Phase::kTrickleDown, true);
    if (!e.stopped) {
        invoke(e, *target, Phase::kAtTarget, true);
        if (!e.stopped_now) invoke(e, *target, Phase::kAtTarget, false);
    }
    for (std::size_t i = 1; bubbles(e.type) && i < path.size() && !e.stopped; i++) invoke(e, *path[i], Phase::kBubbleUp, false);
    e.current = nullptr;
    e.phase = Phase::kNone;
}

void Events::invoke(Event& e, Element& at, Phase phase, bool trickle_down) {
    if (at.removed) return;
    e.current = &at;
    e.phase = phase;
    if (first && !trickle_down) first(e, at);
    const auto it = handlers_.find(at.key);
    if (it == handlers_.end() || at.removed) return;
    const std::shared_ptr<const Entries> entries = it->second;
    for (const Entry& entry : *entries) {
        if (entry.type != e.type || entry.trickle_down != trickle_down) continue;
        try {
            entry.handler(e);
        } catch (const std::exception& problem) {
            e.failed = true;
            std::string type(name(e.type));
            for (char& c : type) c = c == '-' ? '_' : static_cast<char>(c - 'a' + 'A');
            ui_.report({Diagnostic::Severity::kError, "EVENT_HANDLER_FAILED", at.key, type + " handler threw " + problem.what()});
        }
        if (e.stopped_now) return;
    }
}

// --- What an element allows ---------------------------------------------------------------------------------------------

ScopeKind scope_kind(const Element& e) {
    const std::string_view s = e.text("focusScope");
    return s == "group" ? ScopeKind::kGroup : s == "modal" ? ScopeKind::kModal : s == "popup" ? ScopeKind::kPopup : ScopeKind::kNone;
}

bool declares_focusable(const Element& e) {
    const bool* set = e.prop("focusable").boolean();
    return set != nullptr ? *set : e.is("Button") || e.is("TextField");
}

bool can_receive_pointer(const Element* e) { return e != nullptr && !e->removed && e->enabled_in_hierarchy() && e->visible(); }
bool can_focus(const Element* e) { return can_receive_pointer(e) && declares_focusable(*e); }

bool is_inside(const Element* e, const Element* ancestor) {
    while (e != nullptr && e != ancestor) e = e->parent_element();
    return e != nullptr;
}

std::optional<Scrollbar> Scrollbar::of(const Element& e, bool vertical, float scale) {
    const float max = vertical ? e.max_scroll_y : e.max_scroll_x;
    if (max <= 0) return std::nullopt;
    const Rect& r = e.rect;
    const float thick = 4.0f * scale, view = vertical ? r.height : r.width;
    const float length = std::max(thick * 2, view * view / (view + max));
    const float start = (vertical ? r.y : r.x) + (view - length) * ((vertical ? e.scroll_y : e.scroll_x) / max);
    if (vertical) return Scrollbar{{r.right() - thick, r.y, thick, view}, {r.right() - thick, start, thick, length}};
    return Scrollbar{{r.x, r.bottom() - thick, view, thick}, {start, r.bottom() - thick, length, thick}};
}

float Scrollbar::offset_for(float thumb_start, bool vertical, float max_scroll) const {
    const float travel = vertical ? track.height - thumb.height : track.width - thumb.width;
    if (travel <= 0) return 0;
    return std::clamp((thumb_start - (vertical ? track.y : track.x)) / travel, 0.0f, 1.0f) * max_scroll;
}

}  // namespace mason::ui
