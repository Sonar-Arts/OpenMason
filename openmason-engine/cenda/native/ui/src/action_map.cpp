// The player's bindings and the hints that show them.
#include "input.hpp"

#include <algorithm>
#include <charconv>

namespace mason::ui {

namespace {

constexpr std::pair<int, std::string_view> kKeyNames[] = {{32, "Space"}, {256, "Esc"}, {257, "Enter"}, {258, "Tab"}, {259, "Backspace"},
    {260, "Ins"}, {261, "Del"}, {262, "Right"}, {263, "Left"}, {264, "Down"}, {265, "Up"}, {266, "PgUp"}, {267, "PgDn"}, {268, "Home"},
    {269, "End"}, {335, "Num Enter"}};
constexpr std::string_view kButtonNames[] = {"A", "B", "X", "Y", "LB", "RB", "Back", "Start", "Guide", "LS", "RS", "D-Pad Up",
    "D-Pad Right", "D-Pad Down", "D-Pad Left"};

// ASCII: the game font has no arrow glyphs.
std::string key_name(int key) {
    if ((key >= 'A' && key <= 'Z') || (key >= '0' && key <= '9')) return std::string(1, static_cast<char>(key));
    if (key >= 290 && key <= 314) return "F" + std::to_string(key - 289);
    const auto it = std::ranges::find(kKeyNames, key, &std::pair<int, std::string_view>::first);
    return it == std::end(kKeyNames) ? "Key " + std::to_string(key) : std::string(it->second);
}

std::optional<int> parse_int(std::string_view s) {
    if (s.size() > 1 && s[0] == '+' && s[1] != '-') s.remove_prefix(1);
    int n = 0;
    const auto [end, problem] = std::from_chars(s.data(), s.data() + s.size(), n);
    return problem == std::errc() && end == s.data() + s.size() ? std::optional(n) : std::nullopt;
}

// "257": with any modifiers; "258+shift", "32+exact": with exactly these.
std::optional<KeyChord> parse_chord(std::string_view s) {
    s = s.substr(0, s.find_last_not_of('+') + 1);
    const auto word = [&s] {
        const std::size_t plus = std::min(s.find('+'), s.size());
        const std::string_view out = s.substr(0, plus);
        s.remove_prefix(std::min(plus + 1, s.size()));
        return out;
    };
    const auto key = parse_int(word());
    if (!key) return std::nullopt;
    if (s.empty()) return KeyChord{*key};
    int mods = 0;
    while (!s.empty()) {
        std::string m(word());
        for (char& c : m) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        if (m == "shift") mods |= kShift;
        else if (m == "ctrl") mods |= kControl;
        else if (m == "alt") mods |= kAlt;
        else if (m == "super") mods |= kSuper;
        else if (m != "exact") return std::nullopt;  // skipped rather than guessed
    }
    return KeyChord{*key, mods};
}

}  // namespace

std::optional<Action> action_named(std::string_view id) {
    for (std::size_t i = 0; i < kActions; i++) if (name(static_cast<Action>(i)) == id) return static_cast<Action>(i);
    return std::nullopt;
}

ActionMap ActionMap::defaults() {
    return {{{
        {{{265}}, {11}}, {{{264}}, {13}}, {{{263}}, {14}}, {{{262}}, {12}},  // arrows, D-pad
        {{{258, 0}}, {5}}, {{{258, kShift}}, {4}},                           // Tab, bumpers
        {{{257}, {335}, {32, 0}}, {0}}, {{{256}}, {1}},                      // Enter, keypad Enter, Space, A; Escape, B
        {{{266}}, {}}, {{{267}}, {}},
    }}};
}

ActionMap ActionMap::read(const Value& wire) {
    ActionMap out = defaults();
    const Object* fields = wire.object();
    if (fields == nullptr) return out;
    for (std::size_t i = 0; i < kActions; i++) {
        const Value* entries = wire.field(name(static_cast<Action>(i)));
        const Array* list = entries == nullptr ? nullptr : entries->array();
        if (list == nullptr) continue;
        Bindings b;
        for (const Value& entry : *list) {
            const std::string_view s = entry.string() == nullptr ? std::string_view() : std::string_view(*entry.string());
            if (s.starts_with("pad:")) {
                if (const auto button = parse_int(s.substr(4))) b.buttons.push_back(*button);
            } else if (s.starts_with("key:")) {
                if (const auto chord = parse_chord(s.substr(4))) b.keys.push_back(*chord);
            }
        }
        // An empty list unbinds; one with nothing readable in it does not.
        if (list->empty() || !b.keys.empty() || !b.buttons.empty()) out.bindings[i] = std::move(b);
    }
    return out;
}

std::optional<Action> ActionMap::for_key(int key, int mods) const {
    std::optional<Action> loose;
    for (std::size_t i = 0; i < kActions; i++) {
        for (const KeyChord& c : bindings[i].keys) {
            if (!c.matches(key, mods)) continue;
            if (c.mods != -1) return static_cast<Action>(i);
            if (!loose) loose = static_cast<Action>(i);
        }
    }
    return loose;
}

std::optional<Action> ActionMap::for_button(int button) const {
    for (std::size_t i = 0; i < kActions; i++) if (std::ranges::find(bindings[i].buttons, button) != bindings[i].buttons.end()) return static_cast<Action>(i);
    return std::nullopt;
}

std::string ActionMap::glyph(Action action, Device device) const {
    const Bindings& b = bindings[static_cast<std::size_t>(action)];
    if (device == Device::kGamepad && !b.buttons.empty()) {
        const int button = b.buttons.front();
        const bool known = button >= 0 && static_cast<std::size_t>(button) < std::size(kButtonNames);
        return known ? std::string(kButtonNames[button]) : "Button " + std::to_string(button);
    }
    if (b.keys.empty()) return {};
    const KeyChord& c = b.keys.front();
    const int mods = std::max(c.mods, 0);
    std::string out;
    for (const auto& [bit, text] : {std::pair(kControl, "Ctrl+"), std::pair(kAlt, "Alt+"), std::pair(kSuper, "Super+"), std::pair(kShift, "Shift+")}) {
        if ((mods & bit) != 0) out += text;
    }
    return out + key_name(c.key);
}

std::vector<ActionHint> action_hints(const Element& e, const ActionMap& map, Device device) {
    std::vector<ActionHint> out;
    const Object* hints = e.prop("actionHints").object();
    if (hints == nullptr) return out;
    for (const auto& [id, label] : *hints) {
        const auto action = action_named(id);
        if (action && label.string() != nullptr) out.push_back({*action, map.glyph(*action, device), *label.string()});
    }
    return out;
}

}  // namespace mason::ui
