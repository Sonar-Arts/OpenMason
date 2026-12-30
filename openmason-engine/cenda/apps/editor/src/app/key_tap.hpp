// The keys and characters of the editor's windows as they were typed. ImGui only tells what it makes of them, and a UI document that runs in the
// editor wants them as in its game: by the label of the key, with repeats, and whole characters. Java:
// ToolInputTap, which knows only the main window. Which panel they are for is ImGui's focus, whatever window of the desktop got them.
#pragma once

#include <vector>

struct mpl_event;

namespace mason::editor {

class KeyTap {
public:
    KeyTap();
    ~KeyTap();
    KeyTap(const KeyTap&) = delete;
    KeyTap& operator=(const KeyTap&) = delete;

    struct Key {
        int key, action, mods;  // GLFW's, `key` in the keyboard's layout
    };
    // Since they were cleared, in their order.
    std::vector<Key> keys;
    std::vector<char32_t> characters;

    static void tell(const mpl_event& e);  // everyone; what is not of a keyboard is ignored
};

}  // namespace mason::editor
