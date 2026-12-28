// Commands and the keys that run them. A command belongs to a context ("global", or a workspace's id): the same key may do
// different things in different contexts. Rebound keys live in the preferences ("keybind.<id>=Ctrl+S"), as in the Java editor.
#pragma once

#include "core/preferences.hpp"
#include "core/registry.hpp"

#include <functional>
#include <map>

namespace mason::editor {

struct KeyChord {
    int key = 0;  // a GLFW key code; 0 = none
    bool ctrl = false, shift = false, alt = false;

    explicit operator bool() const { return key != 0; }
    std::string text() const;  // "Ctrl+Shift+S", "Numpad +", "Key 290"
    static std::optional<KeyChord> parse(std::string_view text);
    // Not a modifier alone, nor a key the system keeps for itself.
    bool bindable() const;
    friend auto operator<=>(const KeyChord&, const KeyChord&) = default;
};

inline constexpr std::string_view kGlobalContext = "global";

struct Command {
    std::string id;     // "project.save"
    std::string title;  // "Save Project"
    std::string category = "General";
    std::string context = std::string(kGlobalContext);
    KeyChord default_key;
    std::function<void()> run;
    std::function<bool()> enabled;  // none = always
    std::function<std::string()> detail = {};  // what a menu adds to the title now ("Undo" "Move")
};

class Keybinds {
public:
    Keybinds(Registry<Command>& commands, Preferences& preferences) : commands_(commands), preferences_(preferences) {}

    KeyChord key_of(std::string_view command) const;
    std::string label_of(std::string_view command) const { return key_of(command).text(); }
    bool is_custom(std::string_view command) const;
    // The command in the same context that already has this key, or null.
    const Command* conflict(std::string_view command, KeyChord key) const;
    // The command that had the key loses it.
    void bind(std::string_view command, KeyChord key);
    void reset(std::string_view command);
    void reset_all();

    // The command `key` runs in `context`, else the global one; null when neither or it is disabled.
    const Command* find(KeyChord key, std::string_view context) const;
    // Runs it. False when there is none.
    bool dispatch(KeyChord key, std::string_view context) const;
    bool run(std::string_view command) const;

private:
    Registry<Command>& commands_;
    Preferences& preferences_;
};

}  // namespace mason::editor
