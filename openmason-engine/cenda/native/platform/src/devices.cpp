// The captured mouse, the keyboard's layout, the clipboard and gamepads.

#include "internal.hpp"

#include <chrono>
#include <cmath>
#include <string_view>
#include <thread>

using namespace mason::platform;

namespace {

constexpr float kStickOn = 0.6f, kStickOff = 0.35f;  // apart, so that a stick held near one does not chatter

// The clipboard belongs to a window in GLFW's interface only: any will do.
GLFWwindow* any_window() { return windows().empty() ? nullptr : windows().front()->glfw; }

}  // namespace

extern "C" {

int32_t mpl_label_key(int32_t key, const char* label) {
    if (!label) return key;
    const std::string_view l = label;
    if (l == "\u0131") return GLFW_KEY_I;  // Turkish: a capital of either is one of ours
    if (l == "\u017f") return GLFW_KEY_S;
    if (l.size() != 1) return key;
    if (l[0] >= 'a' && l[0] <= 'z') return GLFW_KEY_A + (l[0] - 'a');
    return l[0] >= 'A' && l[0] <= 'Z' ? GLFW_KEY_A + (l[0] - 'A') : key;
}

int32_t mpl_layout_key(int32_t key, int32_t scancode) { return mpl_system() == MPL_SYSTEM_ANY ? key : mpl_label_key(key, glfwGetKeyName(key, scancode)); }

void mpl_capture(mpl_window* w, int32_t captured) {
    if ((captured != 0) == (w->state.captured != 0)) return;
    w->state.captured = captured != 0;
    if (!captured) {
        glfwSetInputMode(w->glfw, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
        drop_cursor_events(w);  // they counted from where it was hidden
        return;
    }
    if (!glfwGetWindowAttrib(w->glfw, GLFW_FOCUSED)) {
        glfwRequestWindowAttention(w->glfw);
        // On Wayland no program takes the focus by itself.
        if (glfwGetPlatform() != GLFW_PLATFORM_WAYLAND) {
            glfwFocusWindow(w->glfw);
            std::this_thread::sleep_for(std::chrono::milliseconds(50));  // until it has it
        }
    }
    glfwSetInputMode(w->glfw, GLFW_CURSOR, GLFW_CURSOR_DISABLED);
    // Without the desktop's acceleration, so that looking feels the same everywhere.
    if (glfwRawMouseMotionSupported()) glfwSetInputMode(w->glfw, GLFW_RAW_MOUSE_MOTION, GLFW_TRUE);
}

void mpl_capture_pause(mpl_window* w) {
    if (!w->state.captured) return;
    glfwSetInputMode(w->glfw, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
}

void mpl_look_skip(mpl_look* look) { look->anchored = 0; }

int32_t mpl_look_move(mpl_look* look, double x, double y, int32_t active, float sensitivity, float* dx, float* dy) {
    const auto to_x = static_cast<float>(x), to_y = static_cast<float>(y);
    const bool looks = active && look->anchored;
    if (looks) {
        *dx = (to_x - look->x) * sensitivity;
        *dy = (look->y - to_y) * sensitivity;
    }
    if (active) look->anchored = 1;
    look->x = to_x;
    look->y = to_y;
    return looks;
}

const char* mpl_clipboard(void) {
    GLFWwindow* const w = any_window();
    const char* const text = w ? glfwGetClipboardString(w) : nullptr;
    return text ? text : "";
}

void mpl_set_clipboard(const char* text) {
    if (GLFWwindow* const w = any_window(); w && text) glfwSetClipboardString(w, text);
}

uint32_t mpl_pads_step(mpl_pads* p, uint32_t buttons, float x, float y) {
    const float directions[] = {-y, x, y, -x};  // up, right, down, left, as the buttons
    for (uint32_t i = 0; i < 4; ++i) {
        const uint32_t bit = 1u << i;
        const bool over = directions[i] > (p->stick & bit ? kStickOff : kStickOn);
        p->stick = over ? p->stick | bit : p->stick & ~bit;
    }
    const uint32_t held = buttons | p->stick << GLFW_GAMEPAD_BUTTON_DPAD_UP;
    const uint32_t changed = held ^ p->held;
    p->held = held;
    return changed;
}

uint32_t mpl_pads_poll(mpl_pads* p) {
    static_assert(MPL_PAD_BUTTONS == GLFW_GAMEPAD_BUTTON_LAST + 1);
    uint32_t held = 0;
    float x = 0, y = 0;
    if (mpl_system() == MPL_SYSTEM_ANY) return mpl_pads_step(p, held, x, y);
    for (int pad = GLFW_JOYSTICK_1; pad <= GLFW_JOYSTICK_LAST; ++pad) {
        GLFWgamepadstate s;
        if (!glfwJoystickIsGamepad(pad) || !glfwGetGamepadState(pad, &s)) continue;
        for (int b = 0; b < MPL_PAD_BUTTONS; ++b) {
            if (s.buttons[b] == GLFW_PRESS) held |= 1u << b;
        }
        const float sx = s.axes[GLFW_GAMEPAD_AXIS_LEFT_X], sy = s.axes[GLFW_GAMEPAD_AXIS_LEFT_Y];
        if (std::abs(sx) > std::abs(x)) x = sx;
        if (std::abs(sy) > std::abs(y)) y = sy;
    }
    return mpl_pads_step(p, held, x, y);
}

}  // extern "C"
