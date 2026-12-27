// Events as scripts see them: kebab-case names and plain tables, positions in logical pixels, elements by key.
#include "script_context.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <initializer_list>
#include <stdexcept>

namespace mason::ui {

namespace {

std::string lower(std::string_view s, char from, char to) {
    std::string out(s);
    for (char& c : out) c = c == from ? to : c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
    return out;
}

// "ui.navigate.up" -> "navigate_up"
std::string action_name(Action a) { return lower(name(a).substr(3), '.', '_'); }

Value finite(float v) {
    if (!std::isfinite(v)) throw std::invalid_argument(kIllegalArgument + ("UI values cannot hold " + java_text(v)));
    return static_cast<double>(v);
}

}  // namespace

std::optional<EventType> event_named(std::string_view event) {
    const std::string wanted = lower(event, '_', '-');
    for (int t = 0; t < kEventTypes; t++) if (name(static_cast<EventType>(t)) == wanted) return static_cast<EventType>(t);
    return std::nullopt;
}

std::string event_names() {
    std::string out;
    for (int t = 0; t < kEventTypes; t++) out.append(t == 0 ? "" : ", ").append(name(static_cast<EventType>(t)));
    return out;
}

Value event_value(const Event& e, float scale) {
    Object out{{"type", name(e.type)}};
    const auto element = [&](const char* field, const Element* at) { if (at != nullptr) out.emplace_back(field, at->key); };
    element("target", e.target.get());
    element("current", e.current);
    out.emplace_back("phase", name(e.phase));
    const auto add = [&](std::initializer_list<Field> fields) { out.insert(out.end(), fields); };
    const float s = scale <= 0 ? 1 : scale;
    // A keyboard or controller click has no position.
    const auto position = [&](const char* field, float v) { if (std::isfinite(v)) out.emplace_back(field, static_cast<double>(v)); };
    switch (e.type) {
        case EventType::kPointerDown: case EventType::kPointerUp: case EventType::kPointerMove: case EventType::kPointerEnter:
        case EventType::kPointerLeave: case EventType::kPointerCancel: case EventType::kClick: {
            const auto [x, y] = e.local();
            position("x", e.x / s);
            position("y", e.y / s);
            position("lx", x / s);
            position("ly", y / s);
            add({{"button", e.button}, {"mods", e.mods}, {"clicks", e.clicks}, {"buttons", e.buttons}, {"device", name(e.device)}});
            break;
        }
        case EventType::kKeyDown: case EventType::kKeyUp:
            add({{"key", e.key}, {"mods", e.mods}, {"repeat", e.repeat}});
            if (e.action) out.emplace_back("action", action_name(*e.action));
            break;
        case EventType::kWheel:
            add({{"x", finite(e.x / s)}, {"y", finite(e.y / s)}, {"dx", finite(e.dx)}, {"dy", finite(e.dy)}, {"mods", e.mods}});
            break;
        case EventType::kTextInput: out.emplace_back("text", e.text); break;
        case EventType::kChange: case EventType::kCommit: add({{"value", e.text}, {"previous", e.previous}}); break;
        case EventType::kComposition: add({{"text", e.text}, {"cursor", e.cursor}}); break;
        case EventType::kNavigate: case EventType::kSubmit: case EventType::kCancel:
            if (e.action) out.emplace_back("action", action_name(*e.action));
            out.emplace_back("repeat", e.repeat);
            break;
        case EventType::kFocusIn: case EventType::kFocusOut: case EventType::kFocus: case EventType::kBlur: element("related", e.related.get()); break;
        case EventType::kDragStart: case EventType::kDragEnter: case EventType::kDragLeave: case EventType::kDragOver: case EventType::kDragDrop:
        case EventType::kDragEnd:
            add({{"x", finite(e.x / s)}, {"y", finite(e.y / s)}});
            if (!e.payload.is_null()) out.emplace_back("payload", e.payload);
            break;
        case EventType::kDismiss: out.emplace_back("reason", name(e.reason)); break;
    }
    return out;
}

void apply_flags(Event& e, int flags) {
    enum { kStop = 1, kStopNow = 2, kPrevent = 4, kAccept = 8 };
    if ((flags & kStopNow) != 0) e.stop_now();
    else if ((flags & kStop) != 0) e.stop();
    if ((flags & kPrevent) != 0) e.prevent();
    if ((flags & kAccept) == 0 || e.type < EventType::kDragStart || e.type > EventType::kDragEnd) return;
    if (e.type != EventType::kDragOver) throw std::logic_error(kIllegalState + std::string("acceptDrop is only valid on DRAG_OVER"));
    e.accept_drop();
}

}  // namespace mason::ui
