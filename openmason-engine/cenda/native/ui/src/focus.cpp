// Keyboard and controller focus: tab order, the search for a neighbour, and the scopes that confine it.
#include "input.hpp"

#include <algorithm>
#include <limits>

namespace mason::ui {

namespace {

bool shows_focus(Device d) { return d == Device::kKeyboard || d == Device::kGamepad; }

int tab_index(const Element& e) {
    const double* n = e.prop("tabIndex").number();
    return n == nullptr ? 0 : static_cast<int>(std::clamp(*n, -2147483648.0, 2147483647.0));
}

// Positive tab indexes first, ascending; the rest in tree order.
int tab_rank(const Element* e) {
    const int t = tab_index(*e);
    return t > 0 ? t : std::numeric_limits<int>::max();
}

void collect(Element& e, std::vector<Element*>& out) {
    if (e.computed.collapsed()) return;
    if (can_focus(&e)) out.push_back(&e);
    for (const ElementPtr& c : e.children) collect(*c, out);
}

std::vector<Element*> by_tab(std::vector<Element*> order) {
    std::erase_if(order, [](const Element* e) { return tab_index(*e) < 0; });
    std::ranges::stable_sort(order, {}, tab_rank);
    return order;
}

// The scope's autofocus element, else its first by Tab, else its first.
Element* first_in(Element& scope) {
    std::vector<Element*> order;
    collect(scope, order);
    for (Element* e : order) if (e->flag("autofocus")) return e;
    const std::vector<Element*> tab = by_tab(order);
    return !tab.empty() ? tab.front() : order.empty() ? nullptr : order.front();
}

// --- The search for a neighbour. It is written for one direction, "ahead": an element as its extent along and across. ---

struct Extent {
    float start, end, side_a, side_b, middle;  // `start` faces where we come from

    Extent(const Rect& r, Action direction) {
        const bool horizontal = direction == Action::kLeft || direction == Action::kRight;
        const bool back = direction == Action::kLeft || direction == Action::kUp;
        start = horizontal ? r.x : r.y;
        end = horizontal ? r.right() : r.bottom();
        middle = horizontal ? r.x + r.width / 2.0f : r.y + r.height / 2.0f;
        side_a = horizontal ? r.y : r.x;
        side_b = horizontal ? r.bottom() : r.right();
        if (back) {
            std::swap(start, end);
            start = -start;
            end = -end;
            middle = -middle;
        }
    }
};

// A candidate lies ahead when its near edge is past the middle and its far edge past the far edge (a wider element
// above is not "to the right"). The gap ahead plus twice the gap across decides; then whose centre is closest across, so
// that a grid keeps its column; then tree order.
Element* nearest(const Element& from, const std::vector<Element*>& candidates, Action direction) {
    const Extent f(from.rect, direction);
    Element* best = nullptr;
    float best_score = std::numeric_limits<float>::max(), best_offset = best_score;
    for (Element* c : candidates) {
        const Extent r(c->rect, direction);
        if (c == &from || !(r.start > f.middle && r.end > f.end)) continue;
        const float across = std::max(0.0f, std::max(r.side_a - f.side_b, f.side_a - r.side_b));
        const float score = std::max(0.0f, r.start - f.end) + 2.0f * across;
        const float offset = std::abs((r.side_a + r.side_b) - (f.side_a + f.side_b)) / 2.0f;
        if (score < best_score || (score == best_score && offset < best_offset)) {
            best_score = score;
            best_offset = offset;
            best = c;
        }
    }
    return best;
}

// What is scrolled out of view is ahead only for focus that is in the same container already: a player walks through a
// list but never jumps onto a row nobody can see.
bool reachable(const Element& candidate, const Element& from) {
    const Rect& a = candidate.rect;
    for (const Element* c = candidate.parent_element(); c != nullptr; c = c->parent_element()) {
        const Rect& b = c->rect;
        const bool seen = a.x < b.right() && b.x < a.right() && a.y < b.bottom() && b.y < a.bottom();
        if (c->clips_children() && !seen) return is_inside(&from, c);
    }
    return true;
}

}  // namespace

// --- Queries --------------------------------------------------------------------------------------------------------------

std::shared_ptr<FocusScope> Focus::scope_of(const Element& e) const {
    const auto it = std::ranges::find_if(scopes_, [&](const auto& s) { return s->element.get() == &e; });
    return it == scopes_.end() ? nullptr : *it;
}

Element* Focus::active_modal() const {
    const auto it = std::find_if(scopes_.rbegin(), scopes_.rend(), [](const auto& s) { return s->kind == ScopeKind::kModal; });
    return it == scopes_.rend() ? nullptr : (*it)->element.get();
}

bool Focus::blocks(const Element& target) const {
    for (auto s = scopes_.rbegin(); s != scopes_.rend(); ++s) {
        if (is_inside(&target, (*s)->element.get())) return false;
        if ((*s)->kind == ScopeKind::kModal) return true;
    }
    return false;
}

std::vector<Element*> Focus::navigation_order() const {
    std::vector<Element*> out;
    collect(scope_root(), out);
    return out;
}

std::vector<Element*> Focus::tab_order() const { return by_tab(navigation_order()); }

ElementPtr Focus::live(const ElementPtr& e) const {
    if (e == nullptr || !e->removed) return e;
    Element* twin = ui_.find(e->key);  // rebuilt by a reload
    return twin == nullptr ? nullptr : twin->shared_from_this();
}

// --- Moving it -------------------------------------------------------------------------------------------------------------

bool Focus::focus(Element& e, Device device) {
    if (!usable(&e)) return false;
    set(&e, device);
    return true;
}

bool Focus::focus_first(Device device) {
    Element* first = first_in(scope_root());
    if (first != nullptr) set(first, device);
    return first != nullptr;
}

bool Focus::navigate(Action action, Device device) {
    if (!can_focus(focused())) return focus_first(device);
    if (Element* next = action == Action::kNext || action == Action::kPrevious ? step(action == Action::kNext) : toward(action)) set(next, device);
    else if (shows_focus(device) && !visible_) set(focused(), device);  // reveals where the pointer left it
    return true;
}

Element* Focus::step(bool forward) const {
    const std::vector<Element*> order = tab_order();
    if (order.empty()) return nullptr;
    const auto at = std::ranges::find(order, focused());
    if (at == order.end()) return forward ? order.front() : order.back();
    const auto n = order.size(), i = static_cast<std::size_t>(at - order.begin());
    return order[(forward ? i + 1 : i + n - 1) % n];
}

Element* Focus::toward(Action direction) const {
    static constexpr std::string_view kProps[] = {"navUp", "navDown", "navLeft", "navRight"};
    Element& from = *focused_;
    if (const std::string key(from.text(kProps[static_cast<std::size_t>(direction)])); !key.empty()) {
        // Relative to the element's own component, else absolute.
        const std::size_t slash = from.key.rfind('/');
        Element* target = slash == std::string::npos ? nullptr : ui_.find(from.key.substr(0, slash + 1) + key);
        if (target == nullptr) target = ui_.find(key);
        if (usable(target)) return target;
        ui_.report({Diagnostic::Severity::kWarning, "NAV_TARGET_MISSING", from.key, "navigation target " + key + " is missing or cannot take focus"});
    }
    std::vector<Element*> candidates = navigation_order();
    std::erase_if(candidates, [&](const Element* c) { return !reachable(*c, from); });
    for (const Element* group = from.parent_element(); group != nullptr && group != &scope_root(); group = group->parent_element()) {
        if (scope_kind(*group) != ScopeKind::kGroup) continue;
        std::vector<Element*> inside = candidates;
        std::erase_if(inside, [&](const Element* c) { return !is_inside(c, group); });
        if (Element* e = nearest(from, inside, direction)) return e;
        break;
    }
    return nearest(from, candidates, direction);
}

void Focus::set(Element* e, Device device) {
    const bool visible = e != nullptr && (device == Device::kProgram ? visible_ : shows_focus(device));
    if (e == focused()) {
        if (e != nullptr && visible != visible_) {
            visible_ = visible;
            e->set_state("focus-visible", visible);
        }
        return;
    }
    const ElementPtr now = e == nullptr ? nullptr : e->shared_from_this();
    const ElementPtr old = std::exchange(focused_, now);
    visible_ = visible;
    const bool left = old != nullptr && !old->removed;
    if (left) {
        old->set_state("focus", false);
        old->set_state("focus-visible", false);
    }
    if (now != nullptr) {
        now->set_state("focus", true);
        now->set_state("focus-visible", visible);
        remember();
    }
    const auto send = [&](EventType type, const ElementPtr& to, const ElementPtr& related) {
        Event event{type};
        event.related = related;
        event.device = device;
        events_.dispatch(event, to);
    };
    if (left) {
        send(EventType::kFocusOut, old, now);
        send(EventType::kBlur, old, now);
    }
    if (now != nullptr && now == focused_) {
        send(EventType::kFocusIn, now, old);
        send(EventType::kFocus, now, old);
        if (device != Device::kMouse) now->scroll_into_view();
    }
    if (changed) changed(old.get(), focused(), device);
}

void Focus::remember() {
    const std::vector<Element*> order = navigation_order();
    last_order_.clear();
    for (Element* e : order) last_order_.push_back(e->shared_from_this());
    last_index_ = static_cast<std::size_t>(std::ranges::find(order, focused()) - order.begin());
}

// To what followed the lost element, then what preceded it, then the scope's first.
void Focus::lose() {
    const auto n = last_order_.size(), at = std::min(last_index_, n);
    for (std::size_t i = 0; i < n; i++) {
        const std::size_t k = at + 1 + i < n ? at + 1 + i : n - 1 - i;  // at+1 .. n-1, then at-1 .. 0
        if (k == at) continue;
        const ElementPtr e = live(last_order_[k]);
        if (usable(e.get())) return set(e.get(), Device::kProgram);
    }
    set(first_in(scope_root()), Device::kProgram);
}

// --- Scopes ------------------------------------------------------------------------------------------------------------------

void Focus::open(Element& e, ScopeKind kind, Element* anchor, std::function<void(DismissReason)> on_dismiss) {
    enter({e.shared_from_this(), kind, false, anchor == nullptr ? nullptr : anchor->shared_from_this(), std::move(on_dismiss), nullptr, false});
}

void Focus::enter(FocusScope scope) {
    if (scope_of(*scope.element) != nullptr) return;
    scope.restore = focused_;
    scope.restore_visible = visible_;
    Element* first = first_in(*scope.element);
    const Device device = visible_ ? Device::kKeyboard : Device::kProgram;
    scopes_.push_back(std::make_shared<FocusScope>(std::move(scope)));
    if (first != nullptr) set(first, device);
    else if (focused_ != nullptr && !in_scope(focused())) set(nullptr, Device::kProgram);
}

void Focus::close(const Element& e) {
    for (std::size_t i = scopes_.size(); i-- > 0;) if (scopes_[i]->element.get() == &e) return close_at(i);
}

void Focus::close_at(std::size_t index) {
    const std::shared_ptr<FocusScope> scope = scopes_[index];
    scopes_.erase(scopes_.begin() + static_cast<std::ptrdiff_t>(index));
    if (focused_ != nullptr && !is_inside(focused(), scope->element.get()) && index != scopes_.size()) return;
    const ElementPtr back = live(scope->restore);
    if (usable(back.get())) set(back.get(), scope->restore_visible ? Device::kKeyboard : Device::kMouse);
    else if (focused_ != nullptr && !usable(focused()) && !(visible_ && focus_first(Device::kKeyboard))) set(nullptr, Device::kProgram);
}

void Focus::sync() {
    for (const auto& s : scopes_) if (ElementPtr twin = live(s->element)) s->element = std::move(twin);
    std::vector<ElementPtr> declared;
    for (Element* e : ui_.focus_scopes()) {
        const ScopeKind kind = scope_kind(*e);
        if ((kind == ScopeKind::kModal || kind == ScopeKind::kPopup) && e->visible()) declared.push_back(e->shared_from_this());
    }
    std::vector<std::shared_ptr<FocusScope>> gone;
    for (auto s = scopes_.rbegin(); s != scopes_.rend(); ++s) {
        const ElementPtr& e = (*s)->element;
        if (e->removed || !e->visible() || ((*s)->declared && std::ranges::find(declared, e) == declared.end())) gone.push_back(*s);
    }
    for (const auto& s : gone) {  // handlers and callbacks may open and close others
        const auto at = std::ranges::find(scopes_, s);
        if (at == scopes_.end()) continue;
        close_at(static_cast<std::size_t>(at - scopes_.begin()));
        if (s->on_dismiss) s->on_dismiss(DismissReason::kHidden);
    }
    for (const ElementPtr& e : declared) enter({e, scope_kind(*e), true, nullptr, {}, nullptr, false});
    validate();
}

void Focus::validate() {
    if (focused_ == nullptr) return;
    if (focused_->removed) {
        if (ElementPtr twin = live(focused_)) {  // it carries the :focus state; its editor starts afresh
            focused_ = std::move(twin);
            if (changed) changed(nullptr, focused(), Device::kProgram);
        }
    }
    if (usable(focused())) remember();
    else lose();
}

void Focus::recycled(std::span<const std::pair<Element*, Element*>> rows) {
    if (focused_ == nullptr) return;
    for (const auto& [row, replacement] : rows) {
        if (!is_inside(focused(), row)) continue;
        if (usable(replacement)) set(replacement, Device::kProgram);
        else lose();
        return;
    }
}

}  // namespace mason::ui
