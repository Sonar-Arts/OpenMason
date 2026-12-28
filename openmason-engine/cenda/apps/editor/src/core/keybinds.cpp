#include "core/keybinds.hpp"

#include "core/log.hpp"

#include <charconv>
#include <utility>

namespace mason::editor {

namespace {

// GLFW key codes (glfw3.h); the core does not depend on the window library.
constexpr int kF1 = 290, kKp0 = 320, kKpDecimal = 330;
constexpr std::pair<int, std::string_view> kNamed[] = {
    {32, "Space"},     {44, ","},         {45, "-"},         {46, "."},          {47, "/"},
    {61, "="},         {256, "Esc"},      {257, "Enter"},    {258, "Tab"},       {259, "Backspace"},
    {261, "Del"},      {334, "Numpad +"}, {333, "Numpad -"}, {kKpDecimal, "Numpad ."}, {335, "Numpad Enter"},
};
constexpr std::string_view kNone = "None";  // a key taken away

std::string pref_key(std::string_view command) { return std::string(pref::kKeybindPrefix) + std::string(command); }

std::string key_name(int key) {
    if ((key >= 'A' && key <= 'Z') || (key >= '0' && key <= '9')) return std::string(1, static_cast<char>(key));
    if (key >= kKp0 && key < kKp0 + 10) return "Numpad " + std::to_string(key - kKp0);
    for (const auto& [code, name] : kNamed) {
        if (code == key) return std::string(name);
    }
    return "Key " + std::to_string(key);
}

int key_code(std::string_view name) {
    if (name.size() == 1 && ((name[0] >= 'A' && name[0] <= 'Z') || (name[0] >= '0' && name[0] <= '9'))) return name[0];
    for (const auto& [code, text] : kNamed) {
        if (text == name) return code;
    }
    if (name.size() == 8 && name.starts_with("Numpad ") && name[7] >= '0' && name[7] <= '9') return kKp0 + (name[7] - '0');
    if (name.starts_with("Key ")) {
        int code = 0;
        const auto r = std::from_chars(name.data() + 4, name.data() + name.size(), code);
        if (r.ec == std::errc{} && r.ptr == name.data() + name.size()) return code;
    }
    return 0;
}

}  // namespace

std::string KeyChord::text() const {
    if (!key) return {};
    return std::string(ctrl ? "Ctrl+" : "") + (shift ? "Shift+" : "") + (alt ? "Alt+" : "") + key_name(key);
}

std::optional<KeyChord> KeyChord::parse(std::string_view text) {
    KeyChord chord;
    for (;;) {
        if (text.starts_with("Ctrl+")) {
            chord.ctrl = true;
            text.remove_prefix(5);
        } else if (text.starts_with("Shift+")) {
            chord.shift = true;
            text.remove_prefix(6);
        } else if (text.starts_with("Alt+")) {
            chord.alt = true;
            text.remove_prefix(4);
        } else {
            break;
        }
    }
    chord.key = key_code(text);
    return chord ? std::optional(chord) : std::nullopt;
}

bool KeyChord::bindable() const {
    constexpr int f11 = kF1 + 10, scroll_lock = 281, print_screen = 283, pause = 284, left_shift = 340, right_super = 347;
    return key && key != f11 && key != scroll_lock && key != print_screen && key != pause &&
           !(key >= left_shift && key <= right_super);
}

KeyChord Keybinds::key_of(std::string_view command) const {
    const Command* c = commands_.find(command);
    if (!c) return {};
    const std::string custom = preferences_.text(pref_key(command));
    if (custom.empty()) return c->default_key;
    if (custom == kNone) return {};
    return KeyChord::parse(custom).value_or(c->default_key);
}

bool Keybinds::is_custom(std::string_view command) const { return !preferences_.text(pref_key(command)).empty(); }

const Command* Keybinds::conflict(std::string_view command, KeyChord key) const {
    const Command* self = commands_.find(command);
    if (!self || !key) return nullptr;
    for (const Command* other : std::as_const(commands_).all()) {
        if (other != self && other->context == self->context && key_of(other->id) == key) return other;
    }
    return nullptr;
}

void Keybinds::bind(std::string_view command, KeyChord key) {
    const Command* c = commands_.find(command);
    if (!c) return;
    if (const Command* loser = conflict(command, key)) preferences_.set(pref_key(loser->id), kNone);
    if (key == c->default_key) preferences_.remove(pref_key(command));
    else preferences_.set(pref_key(command), key ? key.text() : std::string(kNone));
}

void Keybinds::reset(std::string_view command) {
    if (const Command* c = commands_.find(command)) bind(command, c->default_key);
}

void Keybinds::reset_all() {
    for (const Command* c : std::as_const(commands_).all()) preferences_.remove(pref_key(c->id));
}

const Command* Keybinds::find(KeyChord key, std::string_view context) const {
    if (!key) return nullptr;
    const Command* global = nullptr;
    for (const Command* c : std::as_const(commands_).all()) {
        if ((c->context != context && c->context != kGlobalContext) || key_of(c->id) != key) continue;
        if (c->enabled && !c->enabled()) continue;
        if (c->context == context) return c;
        if (!global) global = c;
    }
    return global;
}

bool Keybinds::dispatch(KeyChord key, std::string_view context) const {
    const Command* c = find(key, context);
    return c && run(c->id);
}

bool Keybinds::run(std::string_view command) const {
    const Command* c = commands_.find(command);
    if (!c || !c->run || (c->enabled && !c->enabled())) return false;
    c->run();
    return true;
}

}  // namespace mason::editor
