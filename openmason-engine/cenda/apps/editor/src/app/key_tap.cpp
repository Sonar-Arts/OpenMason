#include "app/key_tap.hpp"

#include "uidoc/stage.hpp"
#include "view/gl.hpp"

namespace mason::editor {

namespace {
std::vector<KeyTap*> g_taps;
}

KeyTap::KeyTap() { g_taps.push_back(this); }
KeyTap::~KeyTap() { std::erase(g_taps, this); }

void KeyTap::listen(GLFWwindow* window) {
    glfwSetKeyCallback(window, [](GLFWwindow*, int key, int scancode, int action, int mods) {
        if (g_taps.empty()) return;
        const int labelled = uidoc::layout_key(key, glfwGetKeyName(key, scancode));
        for (KeyTap* const t : g_taps) t->keys.push_back({labelled, action, mods});
    });
    glfwSetCharCallback(window, [](GLFWwindow*, unsigned character) {
        for (KeyTap* const t : g_taps) t->characters.push_back(static_cast<char32_t>(character));
    });
}

}  // namespace mason::editor
