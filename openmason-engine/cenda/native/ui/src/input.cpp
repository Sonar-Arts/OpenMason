// Routing raw input: who receives it, the default actions, and who consumed it.
#include "input.hpp"

#include <algorithm>
#include <cmath>

namespace mason::ui {

namespace {

// Confirm and back never repeat: a held key must not answer the next prompt too.
bool repeats(Action a) { return a != Action::kSubmit && a != Action::kCancel; }

// GLFW's left and right Shift, Control, Alt, Super.
int modifier_bit(int key) { return key >= 340 && key <= 347 ? 1 << ((key - 340) % 4) : 0; }

int button_bit(int button) { return button >= 0 && button < 31 ? 1 << button : 0; }

bool take(std::set<int>& keys, int key) { return keys.erase(key) > 0; }

bool contains(const std::vector<ElementPtr>& chain, const Element* e) { return std::ranges::find(chain, e, &ElementPtr::get) != chain.end(); }

std::vector<ElementPtr> chain_of(Element* e) {
    std::vector<ElementPtr> out;
    for (; e != nullptr; e = e->parent_element()) out.push_back(e->shared_from_this());
    return out;
}

// Whether `chain` is exactly `e` and its ancestors.
bool same_chain(const Element* e, const std::vector<ElementPtr>& chain) {
    std::size_t i = 0;
    for (; e != nullptr; e = e->parent_element(), i++) if (i >= chain.size() || chain[i].get() != e || e->removed) return false;
    return i == chain.size();
}

}  // namespace

Input::Input(Instance& ui, InputHost host)
    : events(ui), focus(ui, events), drag(ui, events),
      tooltips(ui, settings, host.tooltip ? host.tooltip : [](const Element& e) { return std::string(e.text("tooltip")); }),
      ui_(ui), host_(std::move(host)) {
    focus.changed = [this](Element* before, Element* now, Device device) { focus_changed(before, now, device); };
}

// --- The frame ---------------------------------------------------------------------------------------------------------------

void Input::tick(double dt) {
    if (!(dt > 0)) return;
    events.now += dt;
    if (repeat_) {
        repeat_->in -= dt;
        for (int guard = 0; guard < 8 && repeat_ && repeat_->in <= 0; guard++) {
            repeat_->in += std::max(1e-3, settings.repeat_interval);
            perform(repeat_->action, Device::kGamepad, true);
        }
    }
    tooltips.tick(dt);
}

void Input::sync() {
    const std::vector<ElementPtr> removed = std::exchange(removed_, {});
    forget_reloaded(hover_, "hover");
    forget_reloaded(active_, "active");
    if (pressed_ != nullptr && pressed_->removed) {
        pressed_ = nullptr;
        press_button_ = -1;
    }
    focus.sync();
    drag.sync();
    if (captured_ != nullptr && !can_receive_pointer(captured_.get())) {
        cancel_pointer(captured_);
        release_pointer();
    }
    if (pressed_ != nullptr && !can_receive_pointer(pressed_.get())) {
        cancel_pointer(pressed_);
        pressed_ = nullptr;
        set_active(nullptr);
    }
    if (!std::isnan(x_) && captured_ == nullptr && !drag.active()) set_hover(pick(x_, y_).target.get());
    else std::erase_if(hover_, [](const ElementPtr& e) { return e->removed; });
    tooltips.sync();
    std::erase_if(text_fields_, [](const auto& f) { return f->element->removed; });
    const auto fields = text_fields_;
    for (const auto& f : fields) f->sync();
}

// A reload rebuilds elements with the :hover and :active of those they replace: cleared here, the next pass sets them
// again where they belong.
void Input::forget_reloaded(Chain& chain, const std::string& state) {
    if (std::ranges::none_of(chain, [](const ElementPtr& e) { return e->removed; })) return;
    for (const ElementPtr& e : chain) {
        Element* live = e->removed ? ui_.find(e->key) : e.get();
        if (live != nullptr) live->set_state(state, false);
    }
    chain.clear();
}

// --- Pointer -------------------------------------------------------------------------------------------------------------------

bool Input::on_canvas(float x, float y) const { return x >= 0 && y >= 0 && x < ui_.metrics().width && y < ui_.metrics().height; }

Input::Hit Input::pick(float x, float y) {
    Element* e = ui_.hit(x, y);
    if (focus.active_modal() != nullptr && (e == nullptr || focus.blocks(*e))) return {nullptr, true};
    return {e == nullptr ? nullptr : e->shared_from_this()};
}

Event Input::pointer(EventType type, float x, float y, int button, int mods, int clicks) const {
    Event e(type);
    e.x = x;
    e.y = y;
    e.button = button;
    e.buttons = held_;
    e.mods = mods;
    e.clicks = clicks;
    return e;
}

bool Input::pointer_move(float x, float y) {
    last_device_ = Device::kMouse;
    const bool inside = on_canvas(x, y);
    x_ = inside ? x : NAN;
    y_ = inside ? y : NAN;
    if (drag.active()) {
        const ElementPtr under = inside ? pick(x, y).target : nullptr;
        set_hover(under.get());
        drag.over(under, x, y);
        return true;
    }
    if (captured_ != nullptr) {
        move_captured(x, y);
        return true;
    }
    if (!inside) {
        set_hover(nullptr);
        tooltips.pointer(nullptr, x, y);
        return pressed_ != nullptr;
    }
    const Hit hit = pick(x, y);
    set_hover(hit.target.get());
    tooltips.pointer(hit.target.get(), x, y);
    if (start_pointer_drag(hit.target, x, y)) return true;
    if (can_receive_pointer(hit.target.get())) {
        Event e = pointer(EventType::kPointerMove, x, y, -1, mods_);
        events.dispatch(e, hit.target);
    }
    return hit.target != nullptr || hit.blocked || pressed_ != nullptr;
}

void Input::pointer_leave() {
    x_ = y_ = NAN;
    if (captured_ == nullptr && !drag.active()) set_hover(nullptr);
    tooltips.pointer(nullptr, 0, 0);
}

bool Input::pointer_down(float x, float y, int button, int mods) {
    mods_ = mods;
    held_ |= button_bit(button);
    const bool taken = press(x, y, button, mods);
    if (taken && button >= 0) buttons_taken_.insert(button);
    else buttons_taken_.erase(button);
    return taken;
}

bool Input::press(float x, float y, int button, int mods) {
    last_device_ = Device::kMouse;
    if (!on_canvas(x, y)) return false;
    x_ = x;
    y_ = y;
    if (drag.active()) return true;
    const Hit hit = pick(x, y);
    const ElementPtr& target = hit.target;
    set_hover(target.get());
    tooltips.hide();
    if (dismiss_popups_outside(target) || hit.blocked) return true;
    if (target == nullptr) {
        focus.blur(Device::kMouse);
        return false;
    }
    if (!can_receive_pointer(target.get())) return true;  // disabled: blocks what is below, receives nothing
    count_click(target, button, x, y);
    pressed_ = target;
    press_button_ = button;
    press_x_ = x;
    press_y_ = y;
    drag_checked_ = false;
    if (button == kPrimaryButton) set_active(target.get());
    Event down = pointer(EventType::kPointerDown, x, y, button, mods, last_press_.count);
    events.dispatch(down, target);
    if (down.prevented || button != kPrimaryButton || pressed_ != target || grab_scrollbar(*target, x, y)) return true;
    Element* f = target.get();
    while (f != nullptr && !can_focus(f)) f = f->parent_element();
    if (f == nullptr) {
        focus.blur(Device::kMouse);
        return true;
    }
    const ElementPtr focusable = f->shared_from_this();
    focus.focus(*f, Device::kMouse);
    if (const auto field = text_field(f)) {
        field->press(x, y, last_press_.count, (mods & kShift) != 0);
        captured_ = focusable;
    }
    return true;
}

// Presses of one button on one element, close in time and place, count up.
void Input::count_click(const ElementPtr& target, int button, float x, float y) {
    const float slop = settings.double_click_distance * scale();
    auto& last = last_press_;
    const bool again = target == last.target && button == last.button && events.now - last.time <= settings.double_click_time
        && std::abs(x - last.x) <= slop && std::abs(y - last.y) <= slop;
    last = {target, button, again ? last.count + 1 : 1, events.now, x, y};
}

// A release belongs to whoever took the press: gameplay never sees a button stay down.
bool Input::release_press(int button) { return take(buttons_taken_, button); }

bool Input::pointer_up(float x, float y, int button, int mods) {
    last_device_ = Device::kMouse;
    last_click_ = nullptr;
    mods_ = mods;
    held_ &= ~button_bit(button);
    const bool inside = on_canvas(x, y);
    if (const auto session = drag.session()) {
        const bool ends = button == session->button;
        if (ends) {
            drag.over(inside ? pick(x, y).target : nullptr, x, y);
            drag.drop();
            captured_ = nullptr;
        }
        return release_press(button) || ends;
    }
    const Hit hit = inside ? pick(x, y) : Hit{};
    const bool was_pressed = pressed_ != nullptr && button == press_button_;
    // Only the primary release ends a capture, so only that one is the capture's.
    const bool ends_capture = captured_ != nullptr && button == kPrimaryButton;
    const ElementPtr receiver = captured_ != nullptr ? captured_ : hit.target;
    if (can_receive_pointer(receiver.get())) {
        Event up = pointer(EventType::kPointerUp, x, y, button, mods, last_press_.count);
        events.dispatch(up, receiver);
    }
    if (ends_capture) release_pointer();
    const ElementPtr clicked = was_pressed && !hit.blocked && pressed_ == hit.target && can_receive_pointer(pressed_.get()) ? pressed_ : nullptr;
    if (button == press_button_) {
        pressed_ = nullptr;
        press_button_ = -1;
        set_active(nullptr);
    }
    if (inside) {
        x_ = x;
        y_ = y;
        set_hover(hit.target.get());
    }
    if (clicked != nullptr) {
        last_click_ = clicked;
        Event click = pointer(EventType::kClick, x, y, button, mods, last_press_.count);
        events.dispatch(click, clicked);
    }
    return release_press(button) || was_pressed || ends_capture;
}

bool Input::wheel(float x, float y, float dx, float dy, int mods) {
    last_device_ = Device::kMouse;
    mods_ = mods;
    if (!on_canvas(x, y)) return false;
    tooltips.hide();
    if (drag.active()) return true;
    const Hit hit = pick(x, y);
    if (hit.blocked || hit.target == nullptr) return hit.blocked;
    if (!can_receive_pointer(hit.target.get())) return true;
    Event e(EventType::kWheel);
    e.x = x;
    e.y = y;
    e.dx = dx;
    e.dy = dy;
    e.mods = mods;
    events.dispatch(e, hit.target);
    if (e.prevented) return true;
    if ((mods & kShift) != 0 && dx == 0) std::swap(dx, dy);  // sideways
    scroll_from(hit.target.get(), -dx * settings.wheel_step * scale(), -dy * settings.wheel_step * scale());
    return true;
}

// Each way scrolls the nearest container that can still move there.
void Input::scroll_from(Element* e, float dx, float dy) {
    for (; e != nullptr && (dx != 0 || dy != 0); e = e->parent_element()) {
        if (!e->scroll_container()) continue;
        const float x = e->scroll_x, y = e->scroll_y;
        e->scroll_to(x + dx, y + dy);
        if (e->scroll_x != x) dx = 0;
        if (e->scroll_y != y) dy = 0;
    }
}

bool Input::capture_pointer(Element& e) {
    if (!can_receive_pointer(&e)) return false;
    captured_ = e.shared_from_this();
    return true;
}

void Input::release_pointer() {
    captured_ = nullptr;
    thumb_.reset();
}

void Input::move_captured(float x, float y) {
    if (!can_receive_pointer(captured_.get())) return release_pointer();
    Event e = pointer(EventType::kPointerMove, x, y, -1, mods_);
    events.dispatch(e, captured_);
    if (thumb_) {
        Element& c = *thumb_->container;
        const bool vertical = thumb_->vertical;
        const auto bar = Scrollbar::of(c, vertical, scale());
        if (!bar) return;
        const float to = bar->offset_for((vertical ? y : x) - thumb_->at, vertical, vertical ? c.max_scroll_y : c.max_scroll_x);
        c.scroll_to(vertical ? c.scroll_x : to, vertical ? to : c.scroll_y);
    } else if (const auto field = existing_text_field(captured_.get())) {
        field->drag(x, y);
    }
}

bool Input::grab_scrollbar(Element& target, float x, float y) {
    for (Element* e = &target; e != nullptr; e = e->parent_element()) {
        if (!e->scroll_container()) continue;
        for (const bool vertical : {true, false}) {
            const auto bar = Scrollbar::of(*e, vertical, scale());
            if (!bar || !bar->track.contains(x, y)) continue;
            const Rect& t = bar->thumb;
            // On the track beside the thumb, the thumb jumps to be centred there.
            const float at = !t.contains(x, y) ? (vertical ? t.height : t.width) / 2.0f : vertical ? y - t.y : x - t.x;
            captured_ = e->shared_from_this();
            thumb_ = {captured_, vertical, at};
            move_captured(x, y);
            return true;
        }
    }
    return false;
}

bool Input::start_pointer_drag(const ElementPtr& under, float x, float y) {
    if (pressed_ == nullptr || press_button_ != kPrimaryButton || drag_checked_) return false;
    const float threshold = settings.drag_threshold * scale();
    if (std::abs(x - press_x_) <= threshold && std::abs(y - press_y_) <= threshold) return false;
    drag_checked_ = true;
    Element* source = pressed_.get();
    while (source != nullptr && !source->flag("draggable")) source = source->parent_element();
    if (!can_receive_pointer(source) || !drag.try_start(source->shared_from_this(), press_x_, press_y_, press_button_)) return false;
    pressed_ = nullptr;
    press_button_ = -1;
    set_active(nullptr);
    tooltips.hide();
    drag.over(under, x, y);
    return true;
}

void Input::cancel_pointer(const ElementPtr& e) {
    Event cancel = pointer(EventType::kPointerCancel, x_, y_);
    events.dispatch(cancel, e);
}

// Leaves run innermost first, enters outermost first, so moving between siblings never leaves their parent.
void Input::set_hover(Element* target) {
    if (same_chain(target, hover_)) return;  // nearly every frame
    const Chain next = chain_of(target), before = hover_;
    const auto change = [this](const ElementPtr& e, bool on) {
        e->set_state("hover", on);
        if (!can_receive_pointer(e.get())) return;
        Event event = pointer(on ? EventType::kPointerEnter : EventType::kPointerLeave, x_, y_, -1, mods_);
        events.dispatch(event, e);
    };
    for (const ElementPtr& e : before) if (!contains(next, e.get()) && !e->removed) change(e, false);
    for (auto e = next.rbegin(); e != next.rend(); ++e) if (!contains(before, e->get())) change(*e, true);
    hover_ = next;
}

void Input::set_active(Element* target) {
    if (same_chain(target, active_)) return;
    const Chain next = chain_of(target), before = std::exchange(active_, next);
    for (const ElementPtr& e : before) if (!contains(next, e.get()) && !e->removed) e->set_state("active", false);
    for (const ElementPtr& e : next) if (!contains(before, e.get())) e->set_state("active", true);
}

// --- Keyboard and text ---------------------------------------------------------------------------------------------------------

ElementPtr Input::key_target() const {
    Element* f = focus.focused();
    return (can_focus(f) ? *f : focus.scope_root()).shared_from_this();
}

std::shared_ptr<TextField> Input::focused_text_field() {
    Element* f = focus.focused();
    return can_focus(f) ? text_field(f) : nullptr;
}

std::shared_ptr<TextField> Input::existing_text_field(const Element* e) const {
    const auto it = std::ranges::find_if(text_fields_, [e](const auto& f) { return f->element.get() == e; });
    return it == text_fields_.end() ? nullptr : *it;
}

std::shared_ptr<TextField> Input::text_field(Element* e) {
    if (e == nullptr || !e->is("TextField") || e->removed) return nullptr;
    if (auto existing = existing_text_field(e)) return existing;
    return text_fields_.emplace_back(std::make_shared<TextField>(*this, e->shared_from_this()));
}

void Input::focus_changed(Element* before, Element* now, Device device) {
    if (const auto field = existing_text_field(before)) field->focus_out();
    if (const auto field = text_field(now)) field->focus_in(device);
    tooltips.focus(now, focus.visible());
}

bool Input::key_down(int key, int mods, bool repeat) {
    if (key < 0) return false;
    mods_ = mods | modifier_bit(key);
    last_device_ = Device::kKeyboard;
    if (repeat) {
        // Its press was not taken here, or happened before this document: neither is the repeat.
        if (!keys_down_.contains(key) || !keys_taken_.contains(key)) return false;
    } else {
        keys_down_.insert(key);
        keys_taken_.erase(key);
    }
    tooltips.hide();
    Event e(EventType::kKeyDown);
    e.key = key;
    e.mods = mods;
    e.repeat = repeat;
    e.action = actions.for_key(key, mods);
    events.dispatch(e, key_target());
    bool handled = e.handled();
    if (!handled) {
        if (const auto field = focused_text_field()) handled = field->key(key, mods);
        if (!handled && e.action && (!repeat || repeats(*e.action))) handled = perform(*e.action, Device::kKeyboard, repeat);
    }
    if (repeat) return true;
    handled |= focus.active_modal() != nullptr;
    if (handled) keys_taken_.insert(key);
    return handled;
}

bool Input::key_up(int key, int mods) {
    if (key >= 0) mods_ = mods & ~modifier_bit(key);
    if (!take(keys_down_, key)) return false;
    Event e(EventType::kKeyUp);
    e.key = key;
    e.mods = mods;
    e.action = actions.for_key(key, mods);
    events.dispatch(e, key_target());
    return take(keys_taken_, key);
}

bool Input::text(char32_t c) {
    if (c > 0x10FFFF || (c >= 0xD800 && c < 0xE000)) return false;
    const bool pair = c > 0xFFFF;
    const char16_t units[] = {static_cast<char16_t>(pair ? 0xD800 + ((c - 0x10000) >> 10) : c), static_cast<char16_t>(0xDC00 + (c & 0x3FF))};
    return text(utf8({units, pair ? 2u : 1u}));
}

bool Input::text(const std::string& s) {
    if (s.empty()) return false;
    last_device_ = Device::kKeyboard;
    Event e(EventType::kTextInput);
    e.text = s;
    events.dispatch(e, key_target());
    const auto field = focused_text_field();
    if (field != nullptr && !e.prevented) field->type(s);
    return field != nullptr || e.handled() || focus.active_modal() != nullptr;
}

bool Input::composition(CompositionPhase phase, const std::string& text, int cursor) {
    last_device_ = Device::kKeyboard;
    Event e(EventType::kComposition);
    e.composition = phase;
    e.text = text;
    e.cursor = cursor;
    events.dispatch(e, key_target());
    const auto field = focused_text_field();
    if (field != nullptr && !e.prevented) field->compose(e);
    return field != nullptr || e.handled() || focus.active_modal() != nullptr;
}

// --- Controller and actions ------------------------------------------------------------------------------------------------------

bool Input::gamepad(int button, bool down) {
    if (button < 0 || button >= 15) return false;
    last_device_ = Device::kGamepad;
    if (!down) {
        if (!take(pad_down_, button)) return false;
        if (repeat_ && repeat_->button == button) repeat_.reset();
        return take(pad_taken_, button);
    }
    if (!pad_down_.insert(button).second) return pad_taken_.contains(button);
    pad_taken_.erase(button);
    const auto action = actions.for_button(button);
    bool handled = action && perform(*action, Device::kGamepad, false);
    handled |= focus.active_modal() != nullptr;
    if (handled) pad_taken_.insert(button);
    if (action && repeats(*action)) repeat_ = {button, *action, settings.repeat_delay};
    return handled;
}

bool Input::perform(Action action, Device device, bool repeat) {
    tooltips.hide();
    Event e(action == Action::kSubmit ? EventType::kSubmit : action == Action::kCancel ? EventType::kCancel : EventType::kNavigate);
    e.action = action;
    e.device = device;
    e.repeat = repeat;
    events.dispatch(e, key_target());
    if (e.handled()) return true;
    const std::shared_ptr<DragSession> carried = drag.active() && drag.session()->focus_driven() ? drag.session() : nullptr;
    switch (action) {
        case Action::kSubmit:
            if (carried == nullptr) return submit(device);
            drag.drop();  // on the focused slot, instead of clicking it
            return true;
        case Action::kCancel: return cancel_action();
        case Action::kPageUp: case Action::kPageDown: return page(action == Action::kPageDown);
        default: break;
    }
    const bool moved = focus.navigate(action, device);
    tooltips.focus(focus.focused(), focus.visible());
    if (carried != nullptr && drag.session() == carried) drag.hover(focus.focused() == nullptr ? nullptr : focus.focused()->shared_from_this());
    return moved;
}

bool Input::submit(Device device) {
    if (!can_focus(focus.focused())) return false;
    const ElementPtr f = focus.focused()->shared_from_this();
    if (const auto field = text_field(f.get())) {
        field->commit();
        return true;
    }
    last_click_ = f;
    Event click(EventType::kClick);
    click.button = kPrimaryButton;
    click.clicks = 1;
    click.device = device;
    events.dispatch(click, f);
    return true;
}

bool Input::cancel_action() {
    if (drag.active()) {
        drag.cancel(CancelReason::kEscape);
        release_pointer();
        return true;
    }
    if (focus.scopes().empty() || focus.scopes().back()->kind != ScopeKind::kPopup) return false;
    dismiss_popup(*focus.scopes().back()->element, DismissReason::kCancel);
    return true;
}

bool Input::page(bool down) {
    for (Element* e = focus.focused(); e != nullptr; e = e->parent_element()) {
        if (!e->scroll_container() || e->max_scroll_y <= 0) continue;
        e->scroll_to(e->scroll_x, e->scroll_y + (down ? 1.0f : -1.0f) * e->rect.height * 0.9f);
        return true;
    }
    return false;
}

std::shared_ptr<DragSession> Input::start_drag(Element& source, Value payload, Device device) {
    const ElementPtr from = source.shared_from_this();
    auto session = drag.start(from, std::move(payload), device);
    tooltips.hide();
    Element* f = focus.focused();
    drag.hover(can_receive_pointer(f) ? f->shared_from_this() : from);
    return session;
}

// --- Popups --------------------------------------------------------------------------------------------------------------------------

void Input::show_popup(Element& popup) {
    popup.set_style(Layer::kLocal, "display", nullptr);
    ui_.resolve_styles();
    if (popup.computed.collapsed()) popup.write_style("display", "flex");
}

bool Input::dismiss_popup(Element& popup, DismissReason reason) {
    const ElementPtr keep = popup.shared_from_this();
    const std::shared_ptr<FocusScope> scope = focus.scope_of(popup);
    if (scope == nullptr || scope->kind != ScopeKind::kPopup) return false;
    Event e(EventType::kDismiss);
    e.reason = reason;
    events.dispatch(e, keep);
    if (e.prevented) return false;
    if (scope->declared) popup.write_style("display", "none");
    focus.close(popup);
    if (scope->on_dismiss) scope->on_dismiss(reason);
    return true;
}

// A press outside the open popups closes them from the top down, and does nothing else.
bool Input::dismiss_popups_outside(const ElementPtr& target) {
    bool any = false;
    const auto scopes = focus.scopes();
    for (auto s = scopes.rbegin(); s != scopes.rend(); ++s) {
        const FocusScope& scope = **s;
        if (scope.kind != ScopeKind::kPopup || is_inside(target.get(), scope.element.get())) break;
        any = true;
        if (!dismiss_popup(*scope.element, DismissReason::kOutsidePointer)) break;  // it keeps those beneath open too
        if (scope.anchor != nullptr && is_inside(target.get(), scope.anchor.get())) break;
    }
    return any;
}

// --- Letting go ----------------------------------------------------------------------------------------------------------------------

void Input::cancel_interactions(CancelReason reason) {
    const bool closed = reason == CancelReason::kScreenClosed;
    if (closed || reason == CancelReason::kDisconnect) drag.abandon(reason);
    else drag.cancel(reason);
    held_ = mods_ = 0;
    if (captured_ != nullptr) {
        cancel_pointer(captured_);
        release_pointer();
    }
    if (pressed_ != nullptr) {
        cancel_pointer(pressed_);
        pressed_ = nullptr;
        press_button_ = -1;
        set_active(nullptr);
    }
    for (std::set<int>* keys : {&buttons_taken_, &keys_down_, &keys_taken_, &pad_down_, &pad_taken_}) keys->clear();
    repeat_.reset();
    if (const auto field = focused_text_field()) field->edit.cancel_composition();
    tooltips.clear();
    if (closed || reason == CancelReason::kWindowFocusLost) {
        const auto scopes = focus.scopes();
        for (auto s = scopes.rbegin(); s != scopes.rend(); ++s) dismiss_popup(*(*s)->element, DismissReason::kInteractionCancelled);
        x_ = y_ = NAN;
        set_hover(nullptr);
    }
    if (closed) focus.blur(Device::kProgram);
}

}  // namespace mason::ui
