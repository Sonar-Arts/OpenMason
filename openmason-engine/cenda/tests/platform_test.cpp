// The platform layer (mpl_*, OpenMason #221): its rules against what the Java they replaced answered, and windows and their events on GLFW's
// headless platform.

#include "mason/platform.h"
#include "recorded.hpp"

#include <GLFW/glfw3.h>

#include "glfw_window.hpp"

using namespace recorded;
using Words = std::vector<std::string>;

namespace {

const std::string kFixtures = PLATFORM_FIXTURES "/";

const char* word(const std::string& s) { return s == "~" ? nullptr : s.c_str(); }

void choices() {
    replay(kFixtures + "backend.txt", '|', [](const Words& w, const std::string&) {
        if (w[0] == "version") {
            std::string text = w[1];
            for (std::size_t at; (at = text.find("\\n")) != text.npos;) text.replace(at, 2, "\n");
            const char* const version = mpl_nvidia_version(text.c_str());
            CHECK((version ? version : "null") == w[2]);
            return;
        }
        const int32_t choice = w[7] == "X11" ? MPL_SYSTEM_X11 : w[7] == "WAYLAND" ? MPL_SYSTEM_WAYLAND : w[7] == "HEADLESS" ? MPL_SYSTEM_HEADLESS : MPL_SYSTEM_ANY;
        int32_t warning = -1;
        const char* reason = nullptr;
        CHECK(mpl_choose_system(w[1] == "PREFER_X11" ? MPL_POLICY_X11 : MPL_POLICY_WAYLAND, w[2] == "1", word(w[3]), word(w[4]), w[5] == "1", w[6] == "1", &warning, &reason) == choice);
        CHECK(warning == number(w[8]) && reason && *reason);
    });
}

void maths() {
    replay(kFixtures + "window_math.txt", ' ', [](const Words& w, const std::string& line) {
        if (w[0] == "scale") {
            CHECK(same(mpl_scale(number(w[1]), number(w[2])), real64(w[3])));
        } else if (w[0] == "overlap") {
            int32_t v[8];
            for (std::size_t i = 0; i < 8; ++i) v[i] = number(w[i + 1]);
            CHECK(mpl_overlap(v, v + 4) == number<int64_t>(w[9]));
        } else {
            const Words l = split(line, '|');
            CHECK(mpl_label_key(number(l[1]), word(l[2])) == number(l[3]));
        }
    });
}

void looking() {
    mpl_look look{};
    float sensitivity = 0.1f;
    replay(kFixtures + "pointer_look.txt", ' ', [&](const Words& w, const std::string&) {
        if (w[0] == "anchor" || w[0] == "skip") {
            mpl_look_skip(&look);
        } else if (w[0] == "sensitivity") {
            sensitivity = real(w[1]);
        } else {
            float dx = 0, dy = 0;
            CHECK(mpl_look_move(&look, real64(w[1]), real64(w[2]), number(w[3]), sensitivity, &dx, &dy) == number(w[4]));
            CHECK(same(dx, real(w[5])) && same(dy, real(w[6])));
        }
    });
}

void gamepads() {
    mpl_pads pads{};
    replay(kFixtures + "gamepad.txt", ' ', [&](const Words& w, const std::string& line) {
        if (w[0] == "pads") {
            pads = {};
            return;
        }
        const uint32_t changed = mpl_pads_step(&pads, number<uint32_t>(w[1], 16), real(w[2]), real(w[3]));
        std::string said = w[0] + ' ' + w[1] + ' ' + w[2] + ' ' + w[3];
        for (uint32_t b = 0; b < MPL_PAD_BUTTONS; ++b) {
            if (changed >> b & 1) said += ' ' + std::to_string(b) + (pads.held >> b & 1 ? '+' : '-');
        }
        CHECK(said == line);
    });
}

void pace() {
    mpl_frames frames{};
    replay(kFixtures + "timing.txt", ' ', [&](const Words& w, const std::string&) {
        if (w[0] == "budget") {
            CHECK(mpl_frame_budget(number(w[1]), number(w[2]), number(w[3])) == number<int64_t>(w[4]));
        } else if (w[0] == "left") {
            CHECK(mpl_frame_rest(number<int64_t>(w[1]), number<int64_t>(w[2])) == number<int64_t>(w[3]));
        } else if (w[0] == "timer") {
            frames = {};
            frames.most_delta = real(w[1]);
        } else if (w[0] == "start") {
            frames.started = 1;
            frames.last = number<int64_t>(w[1]);
        } else if (w[0] == "tick") {
            CHECK(same(mpl_frame_step(&frames, number<int64_t>(w[1])), real(w[2])));
        }  // the rest is mason/fixed_step.h's
    });
}

int warnings = 0;

// What a user does, through the callbacks that GLFW would call.
void press(GLFWwindow* g, int key, int action) {
    const GLFWkeyfun f = glfwSetKeyCallback(g, nullptr);
    glfwSetKeyCallback(g, f);
    f(g, key, 0, action, 0);
}
void move(GLFWwindow* g, double x, double y) {
    const GLFWcursorposfun f = glfwSetCursorPosCallback(g, nullptr);
    glfwSetCursorPosCallback(g, f);
    glfwSetCursorPos(g, x, y);
    f(g, x, y);
}
void click(GLFWwindow* g, int button) {
    const GLFWmousebuttonfun f = glfwSetMouseButtonCallback(g, nullptr);
    glfwSetMouseButtonCallback(g, f);
    f(g, button, GLFW_PRESS, 0);
}

int32_t next() {
    mpl_event e{};
    return mpl_next(&e) ? e.type : 0;
}

// Returns false where there is no OpenGL.
bool a_window() {
    mpl_set_log([](int32_t level, const char* text) {
        if (level < MPL_LOG_WARNING) return;
        ++warnings;
        std::fprintf(stderr, "  %s\n", text);
    });
    mpl_window_desc d{};
    d.title = "test";
    d.width = 640;
    d.height = 360;
    d.gl_major = d.gl_minor = 3;
    d.flags = MPL_WINDOW_CENTERED | MPL_WINDOW_FORWARD;
    CHECK(!mpl_window_create(&d));  // not started
    CHECK(mpl_start(MPL_POLICY_X11, "headless", 0) && mpl_start(MPL_POLICY_X11, "x11", 0) && mpl_system() == MPL_SYSTEM_HEADLESS);
    mpl_window* const w = mpl_window_create(&d);
    if (!w) return std::printf("no window: %s\n", mpl_last_error()), mpl_stop(), false;
    const mpl_window_state& s = *mpl_window_get_state(w);
    GLFWwindow* const g = mason::platform::glfw_window(w);
    CHECK(s.width == 640 && s.height == 360 && s.window_width == 640 && s.scale_x == 1 && s.refresh_hz > 0);
    CHECK(mpl_window_is_current(w) && mpl_gl_function("glClear") && !mpl_window_closing(w));
    while (next()) {}

    // In their order, and the state goes along: Control is still held when V comes, although it is up again by now.
    press(g, GLFW_KEY_LEFT_CONTROL, GLFW_PRESS);
    press(g, GLFW_KEY_V, GLFW_PRESS);
    press(g, GLFW_KEY_LEFT_CONTROL, GLFW_RELEASE);
    press(g, GLFW_KEY_UNKNOWN, GLFW_PRESS);
    CHECK(!s.keys[GLFW_KEY_LEFT_CONTROL]);
    CHECK(next() == MPL_EVENT_KEY && next() == MPL_EVENT_KEY && s.keys[GLFW_KEY_LEFT_CONTROL] && s.keys[GLFW_KEY_V]);
    CHECK(next() == MPL_EVENT_KEY && !s.keys[GLFW_KEY_LEFT_CONTROL] && next() == MPL_EVENT_KEY && !next());

    // A click counts where it was made.
    move(g, 10, 20);
    click(g, 0);
    move(g, 300, 200);
    CHECK(next() == MPL_EVENT_CURSOR && next() == MPL_EVENT_BUTTON && s.cursor_x == 10 && s.cursor_y == 20);
    CHECK(next() == MPL_EVENT_CURSOR && s.cursor_x == 300 && !next());

    // A new size; reading it before its event comes makes that one superfluous.
    mpl_window_resize(w, 800, 400);
    CHECK(s.width == 640);
    int pixels = 0, sizes = 0;
    for (int32_t t; (t = next());) pixels += t == MPL_EVENT_PIXELS, sizes += t == MPL_EVENT_SIZE;
    CHECK(pixels == 1 && sizes == 1 && s.width == 800 && s.window_height == 400);
    int viewport[4]{};
    reinterpret_cast<void (*)(unsigned, int*)>(mpl_gl_function("glGetIntegerv"))(0x0BA2, viewport);
    CHECK(viewport[2] == 800 && viewport[3] == 400);
    mpl_window_resize(w, 640, 360);
    mpl_window_sync(w);
    CHECK(s.width == 640 && next() == MPL_EVENT_SIZE && !next());

    // Over the whole monitor and back; asking twice changes nothing.
    const GLFWvidmode* const mode = glfwGetVideoMode(glfwGetPrimaryMonitor());
    CHECK(!mpl_window_fullscreen(w));
    mpl_window_set_fullscreen(w, 1);
    mpl_window_set_fullscreen(w, 1);
    mpl_window_sync(w);  // the headless platform sends no event for this one
    while (next()) {}
    CHECK(mpl_window_fullscreen(w) && s.width == mode->width && s.window_height == mode->height);
    mpl_window_set_fullscreen(w, 0);
    while (next()) {}
    CHECK(!mpl_window_fullscreen(w) && s.width == 640 && s.window_height == 360);

    // Letting go of the mouse drops the moves made while it was hidden.
    mpl_capture(w, 1);
    CHECK(s.captured && glfwGetInputMode(g, GLFW_CURSOR) == GLFW_CURSOR_DISABLED);
    while (next()) {}
    move(g, 5000, 5000);
    press(g, GLFW_KEY_E, GLFW_PRESS);
    mpl_capture_pause(w);
    CHECK(s.captured && glfwGetInputMode(g, GLFW_CURSOR) == GLFW_CURSOR_NORMAL);
    mpl_capture(w, 0);
    CHECK(!s.captured && next() == MPL_EVENT_KEY && !next());

    mpl_set_clipboard("h\u00e9");
    CHECK(std::string(mpl_clipboard()) == "h\u00e9");

    // Its close button: a flag, or only a question.
    const GLFWwindowclosefun close = glfwSetWindowCloseCallback(g, nullptr);
    glfwSetWindowCloseCallback(g, close);
    mpl_window_ask_to_close(w, 1);
    glfwSetWindowShouldClose(g, GLFW_TRUE);
    close(g);
    CHECK(next() == MPL_EVENT_CLOSE && !mpl_window_closing(w));
    mpl_frames f{};
    f.most_delta = 0.1f;
    CHECK(mpl_frame_begin(&f, w));
    const int64_t begun = f.begun;
    CHECK(mpl_frame_delta(&f) < 0.1f);
    mpl_frame_end(&f, w, 5'000'000);
    CHECK(mpl_frame_begin(&f, w) && f.begun - begun >= 5'000'000);
    mpl_window_close(w, 1);
    CHECK(!mpl_frame_begin(&f, w));

    CHECK(warnings == 0);
    mpl_stop();
    CHECK(mpl_system() == MPL_SYSTEM_ANY && !next());
    return true;
}

}  // namespace

int main() {
    choices();
    maths();
    looking();
    gamepads();
    pace();
    if (!a_window()) std::puts("windows: skipped");
    return failures ? 1 : 0;
}
