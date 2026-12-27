// Drag and drop, and tooltips: what follows the pointer or the focus over elements.
#include "input.hpp"

#include <algorithm>

namespace mason::ui {

// --- Drag and drop ---------------------------------------------------------------------------------------------------------

bool Drag::try_start(const ElementPtr& pressed, float x, float y, int button) {
    Event start(EventType::kDragStart);
    start.x = x;
    start.y = y;
    events_.dispatch(start, pressed);
    if (start.payload.is_null() || start.prevented) return false;
    begin(pressed, std::move(start.payload), x, y, button, Device::kMouse);
    return true;
}

std::shared_ptr<DragSession> Drag::start(const ElementPtr& source, Value payload, Device device) {
    cancel(CancelReason::kProgram);
    return begin(source, std::move(payload), NAN, NAN, kPrimaryButton, device == Device::kMouse ? Device::kProgram : device);
}

std::shared_ptr<DragSession> Drag::begin(ElementPtr source, Value payload, float x, float y, int button, Device device) {
    if (latest_ != nullptr) latest_->superseded = true;
    session_ = latest_ = std::make_shared<DragSession>(DragSession{next_id_++, std::move(source), std::move(payload), button, device, nullptr, nullptr});
    x_ = x;
    y_ = y;
    return session_;
}

void Drag::hover(const ElementPtr& under) {
    if (under == nullptr) over(nullptr, NAN, NAN);
    else over(under, under->rect.x + under->rect.width / 2.0f, under->rect.y + under->rect.height / 2.0f);
}

void Drag::send(EventType type, const std::shared_ptr<DragSession>& s, const ElementPtr& target) const {
    Event e(type);
    e.x = x_;
    e.y = y_;
    e.drag = s;
    e.payload = s->payload;
    events_.dispatch(e, target);
}

void Drag::over(const ElementPtr& under, float x, float y) {
    const std::shared_ptr<DragSession> s = session_;
    if (s == nullptr) return;
    x_ = x;
    y_ = y;
    std::vector<ElementPtr> chain;
    for (Element* e = under.get(); e != nullptr; e = e->parent_element()) if (can_receive_pointer(e)) chain.push_back(e->shared_from_this());
    const std::vector<ElementPtr> previous = std::exchange(chain_, chain);
    const auto in = [](const std::vector<ElementPtr>& c, const ElementPtr& e) { return std::ranges::find(c, e) != c.end(); };
    for (const ElementPtr& e : previous) {
        if (in(chain, e) || e->removed) continue;
        send(EventType::kDragLeave, s, e);
        if (session_ != s) return;  // a handler ended the drag
    }
    for (auto e = chain.rbegin(); e != chain.rend(); ++e) {
        if (in(previous, *e)) continue;
        send(EventType::kDragEnter, s, *e);
        if (session_ != s) return;
    }
    s->acceptor = nullptr;
    if (can_receive_pointer(under.get())) send(EventType::kDragOver, s, under);
}

void Drag::drop() {
    const std::shared_ptr<DragSession> s = session_;
    if (s == nullptr) return;
    const ElementPtr target = s->acceptor;
    if (!can_receive_pointer(target.get())) return end(CancelReason::kRejected, nullptr);
    Event e(EventType::kDragDrop);
    e.x = x_;
    e.y = y_;
    e.drag = s;
    e.payload = s->payload;
    events_.dispatch(e, target);
    if (session_ != s) return;  // the handler cancelled the drag itself
    // A handler that threw may not have taken the payload: the source keeps it.
    end(CancelReason::kRejected, e.prevented || e.failed ? nullptr : target);
}

void Drag::abandon(CancelReason reason) {
    cancel(reason);
    if (latest_ != nullptr) latest_->superseded = true;
}

ElementPtr Drag::twin(const ElementPtr& e) const {
    Element* t = e != nullptr && e->removed ? ui_.find(e->key) : nullptr;
    return t == nullptr ? e : t->shared_from_this();
}

void Drag::sync() {
    const std::shared_ptr<DragSession> s = session_;
    if (s == nullptr) return;
    s->source = twin(s->source);
    s->acceptor = twin(s->acceptor);
    for (ElementPtr& e : chain_) e = twin(e);
    if (!can_receive_pointer(s->source.get())) cancel(CancelReason::kSourceRemoved);
    else if (s->acceptor != nullptr && !can_receive_pointer(s->acceptor.get())) cancel(CancelReason::kTargetRemoved);
    else std::erase_if(chain_, [](const ElementPtr& e) { return !can_receive_pointer(e.get()); });
}

// Every way a drag ends comes here: exactly one kDragEnd, to the source or, when that was removed, to the root.
void Drag::end(CancelReason reason, const ElementPtr& dropped_on) {
    const std::shared_ptr<DragSession> s = std::exchange(session_, nullptr);
    const std::vector<ElementPtr> left = chain_;
    for (const ElementPtr& e : left) if (!e->removed) send(EventType::kDragLeave, s, e);
    chain_.clear();
    s->drop_target = dropped_on;
    s->outcome = dropped_on != nullptr ? DragSession::Outcome::kDropped : DragSession::Outcome::kCancelled;
    if (dropped_on == nullptr) s->cancel_reason = reason;
    send(EventType::kDragEnd, s, s->source->removed ? ui_.root().shared_from_this() : s->source);
}

// --- Tooltips ---------------------------------------------------------------------------------------------------------------

// The element, or the nearest one above it, that has a tooltip; none when that one takes no input.
ElementPtr Tooltips::owner(Element* e) const {
    while (e != nullptr && text_(*e).empty()) e = e->parent_element();
    return can_receive_pointer(e) ? e->shared_from_this() : nullptr;
}

void Tooltips::pointer(Element* under, float x, float y) {
    ElementPtr over = owner(under);
    x_ = x;
    y_ = y;
    if (over != hovered_) {
        hovered_ = std::move(over);
        hovered_for_ = 0;
        suppressed_ = false;
        if (current_ && !current_->from_focus) current_.reset();
    }
    refresh();
}

void Tooltips::focus(Element* focused, bool visible) {
    focused_ = visible ? owner(focused) : nullptr;
    if (current_ && current_->from_focus && current_->target != focused_) current_.reset();
    refresh();
}

void Tooltips::tick(double dt) {
    if (hovered_ != nullptr && !suppressed_) hovered_for_ += dt;
    refresh();
}

void Tooltips::hide() {
    suppressed_ = true;
    if (current_ && !current_->from_focus) current_.reset();
}

void Tooltips::clear() {
    hovered_ = focused_ = nullptr;
    current_.reset();
    hovered_for_ = 0;
    suppressed_ = false;
}

void Tooltips::sync() {
    if (!can_receive_pointer(hovered_.get())) hovered_ = nullptr;
    if (!can_receive_pointer(focused_.get())) focused_ = nullptr;
    if (current_ && !can_receive_pointer(current_->target.get())) current_.reset();
    refresh();
}

void Tooltips::refresh() {
    const bool hidden = hovered_ == nullptr || suppressed_ || ui_.pointer_ghost_shown();
    if (!hidden && hovered_for_ >= settings_.tooltip_delay) {
        if (std::string text = text_(*hovered_); !text.empty()) {
            current_ = {hovered_, std::move(text), hovered_->rect, x_, y_, false};
            return;
        }
    }
    if (focused_ != nullptr) {
        if (std::string text = text_(*focused_); !text.empty()) {
            const Rect& r = focused_->rect;
            current_ = {focused_, std::move(text), r, r.x, r.bottom(), true};
            return;
        }
    }
    if (current_ && (current_->from_focus ? focused_ == nullptr : hidden)) current_.reset();
}

}  // namespace mason::ui
