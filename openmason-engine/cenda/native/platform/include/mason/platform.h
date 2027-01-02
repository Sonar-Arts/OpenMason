/* Mason platform (mpl_*): windows with an OpenGL context, their events, the captured mouse, gamepads, the clipboard and the pace of
 * frames, over GLFW, which is built in (OpenMason #221). One layer for a game and for the editor.
 *
 * Its own library, libmason_platform, so that a server never carries a window system; the editor links the same code into itself.
 * Never load another GLFW into the process. Consumed by Java via FFM (com.openmason.engine.platform).
 *
 *  - EVENTS. mpl_poll collects what happened since the last one, for all windows. mpl_next hands the events over one by one, in the
 *    order they came, and brings mpl_window_state along with each: while a host handles a key press, the held keys and the
 *    size are those of that moment. Nothing waits for the next frame.
 *  - TWO KINDS OF COORDINATES. The desktop counts in its own units, the framebuffer in pixels; on Wayland and with a scaled display they
 *    differ. A cursor is in the desktop's; times `scale` it is in pixels.
 *  - KEYS, buttons, actions, modifiers and gamepad buttons have GLFW's numbers (mason/input.h).
 *
 * THREADS. All of it belongs to the thread that called mpl_start, which must be the process's first one on macOS; only the parts that
 * say so need no window system. Strings are UTF-8. Time is in nanoseconds. */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MPL_ABI_VERSION 1

int32_t mpl_abi_version(void);

/* ---- What it has to say ------------------------------------------------------------------------------------------------------------ */

enum { MPL_LOG_DEBUG = 0, MPL_LOG_INFO = 1, MPL_LOG_WARNING = 2, MPL_LOG_GL = 3 /* from the graphics driver, while the call runs */ };
typedef void (*mpl_log)(int32_t level, const char* text);
void mpl_set_log(mpl_log log); /* NULL: warnings go to stderr, the rest nowhere */

/* Why the last call on this thread failed. */
const char* mpl_last_error(void);

/* ---- The window system ---------------------------------------------------------------------------------------------------------------- */

/* What a host wants on Linux when nobody says otherwise. */
enum {
    MPL_POLICY_WAYLAND = 0, /* Wayland on a Wayland desktop, unless the NVIDIA driver is one that crashes there */
    MPL_POLICY_X11 = 1      /* X11, on such a desktop XWayland: a Wayland program may not place its windows, and a panel dragged out is one */
};
enum {
    MPL_SYSTEM_ANY = 0, /* the one GLFW picks */
    MPL_SYSTEM_X11 = 1,
    MPL_SYSTEM_WAYLAND = 2,
    MPL_SYSTEM_HEADLESS = 3, /* no desktop: a framebuffer of exactly the size asked for */
    MPL_SYSTEM_WINDOWS = 4,
    MPL_SYSTEM_MACOS = 5
};

/* Starts it. wanted: "x11", "wayland", "headless", "any", or NULL, "auto" and all else for the policy. keep_threaded_gl: leave the threaded
 * mode of NVIDIA's driver on; it is off otherwise, because it garbles what Skia paints. Only the first call of several counts.
 * Returns 1, or 0 when there is no display. */
int32_t mpl_start(int32_t policy, const char* wanted, int32_t keep_threaded_gl);
void mpl_stop(void);              /* also closes the windows that are left */
int32_t mpl_system(void);         /* MPL_SYSTEM_*, ANY before mpl_start */
const char* mpl_system_name(void); /* "Wayland", "X11", "Win32", "Cocoa", "headless" or "none" */

/* The choice alone: needs no window system. driver: NVIDIA's version, NULL = none. Returns MPL_SYSTEM_ANY .. HEADLESS;
 * *warning: a wish that cannot be met. *reason (may be NULL): valid until the thread's next call. */
int32_t mpl_choose_system(int32_t policy, int32_t is_linux, const char* wanted, const char* driver, int32_t has_x11, int32_t has_wayland, int32_t* warning,
                          const char** reason);
/* The version in the text of /proc/driver/nvidia/version, or NULL. Valid until the thread's next call. */
const char* mpl_nvidia_version(const char* text);

/* ---- Windows ------------------------------------------------------------------------------------------------------------------------------ */

enum {
    MPL_WINDOW_COMPATIBILITY = 1, /* a compatibility profile instead of a core one */
    MPL_WINDOW_FORWARD = 2,       /* forward compatible: macOS wants it for core */
    MPL_WINDOW_DEBUG = 4,         /* a debug context; what the driver says goes to the log */
    MPL_WINDOW_HIDDEN = 8,
    MPL_WINDOW_FIXED = 16,        /* the user cannot resize it */
    MPL_WINDOW_CENTERED = 32,     /* on the first monitor; Wayland places windows itself */
    MPL_WINDOW_MAXIMIZED = 64,
    MPL_WINDOW_DISPLAY_SCALE = 128 /* the size grows with the scale of the display */
};

typedef struct mpl_window_desc {
    const char* title;
    const char* app_id;       /* what desktops on Linux know the program by; NULL = none */
    int32_t width, height;    /* the desktop's units */
    int32_t fallback_width, fallback_height; /* tried when that fails; 0 = not */
    int32_t min_width, min_height;           /* 0 = none */
    int32_t gl_major, gl_minor;
    int32_t flags;
    int32_t swap_interval;    /* 0 = never wait for the display */
    const uint8_t* icon;      /* RGBA; only X11 and Windows take one. NULL = none */
    int32_t icon_width, icon_height;
} mpl_window_desc;

typedef struct mpl_window mpl_window;

/* A window with its context, current on this thread. NULL on failure. */
mpl_window* mpl_window_create(const mpl_window_desc* desc);
void mpl_window_destroy(mpl_window* w);

/* As of the last event taken with mpl_next. Valid while the window is. */
typedef struct mpl_window_state {
    int32_t width, height;               /* of the framebuffer, pixels */
    int32_t window_width, window_height; /* the desktop's units */
    double scale_x, scale_y;             /* pixels per unit */
    double cursor_x, cursor_y;           /* the desktop's units */
    int32_t refresh_hz;                  /* of the monitor most of it is on; where nobody knows that (Wayland), of the fastest */
    int32_t captured;                    /* mpl_capture */
    uint8_t keys[352];                   /* 1 = held, by key; 349 of them count */
} mpl_window_state;
const mpl_window_state* mpl_window_get_state(const mpl_window* w);

/* Now, not as of an event. */
int32_t mpl_window_focused(const mpl_window* w);
int32_t mpl_window_maximized(const mpl_window* w);
void mpl_window_size(const mpl_window* w, int32_t* width, int32_t* height); /* the desktop's units */

/* A desktop may refuse a size, or take its time: mpl_window_sync reads what it really is into the state. */
void mpl_window_resize(mpl_window* w, int32_t width, int32_t height);
void mpl_window_sync(mpl_window* w);
/* Over the whole monitor, which keeps its mode, or back to the size and place it had. Like a resize: the new size comes with the events. Of several
 * monitors the one most of the window is on; where nobody knows that (Wayland), the fastest. It stays up when it loses the focus. */
void mpl_window_set_fullscreen(mpl_window* w, int32_t fullscreen);
int32_t mpl_window_fullscreen(const mpl_window* w);
void mpl_window_set_title(mpl_window* w, const char* title);

/* Whether it should close. With `ask` its close button only sends MPL_EVENT_CLOSE. */
int32_t mpl_window_closing(const mpl_window* w);
void mpl_window_close(mpl_window* w, int32_t closing);
void mpl_window_ask_to_close(mpl_window* w, int32_t ask);

void mpl_window_swap(mpl_window* w);
void mpl_window_swap_interval(mpl_window* w, int32_t interval);
int32_t mpl_window_is_current(const mpl_window* w);
void mpl_window_make_current(mpl_window* w); /* NULL: no context */
void* mpl_gl_function(const char* name);     /* of the current context; NULL when it has none of the name */

/* ---- Events ----------------------------------------------------------------------------------------------------------------------------------- */

enum {
    MPL_EVENT_KEY = 1,      /* a: key or -1, b: scancode, c: action, d: modifiers */
    MPL_EVENT_CHARACTER = 2, /* a: code point */
    MPL_EVENT_BUTTON = 3,   /* a: button, b: action, c: modifiers */
    MPL_EVENT_CURSOR = 4,   /* x, y: the desktop's units */
    MPL_EVENT_SCROLL = 5,   /* x, y: steps */
    MPL_EVENT_FOCUS = 6,    /* a: 1 = has it */
    MPL_EVENT_PIXELS = 7,   /* a, b: the framebuffer's new size; the viewport already has it */
    MPL_EVENT_SIZE = 8,     /* a, b: new size in the desktop's units; c: maximized, d: minimized */
    MPL_EVENT_CLOSE = 9
};
typedef struct mpl_event {
    mpl_window* window;
    int32_t type;
    int32_t a, b, c, d;
    int32_t reserved;
    double x, y;
} mpl_event;

void mpl_poll(void);
void mpl_wait(double seconds); /* the same, once there is something, or after so long */
int32_t mpl_next(mpl_event* out); /* 0: that was all */

/* The key by the label it has on this keyboard: Ctrl+Z on a German one is the key that says Z. */
int32_t mpl_layout_key(int32_t key, int32_t scancode);
int32_t mpl_label_key(int32_t key, const char* label); /* the rule alone; label: what the key prints, NULL = nothing */

/* ---- The captured mouse --------------------------------------------------------------------------------------------------------------------------- */

/* Hides the cursor and holds it, with motion as the device reports it, or lets it go. Asks for the focus first. */
void mpl_capture(mpl_window* w, int32_t captured);
/* Lets go of the cursor, but the window still counts as captured: it lost the focus. */
void mpl_capture_pause(mpl_window* w);

/* How far to look after a cursor event. The first one after a capture only says where the cursor is, so nothing jumps. Zeroed to begin with. */
typedef struct mpl_look {
    float x, y;
    int32_t anchored;
} mpl_look;
void mpl_look_skip(mpl_look* look); /* the next move does not count: after a capture and after a release */
/* active: captured, and the host wants it. Returns 1 and writes how far, up is positive; 0: nothing to do. */
int32_t mpl_look_move(mpl_look* look, double x, double y, int32_t active, float sensitivity, float* dx, float* dy);

/* ---- Clipboard, gamepads --------------------------------------------------------------------------------------------------------------------------------- */

const char* mpl_clipboard(void); /* "" when it holds no text; valid until the next call */
void mpl_set_clipboard(const char* text);

enum { MPL_PAD_BUTTONS = 15 };
/* What all gamepads together hold; one with the widest-moved left stick, which also counts as the direction buttons. Zeroed to begin with. */
typedef struct mpl_pads {
    uint32_t held;  /* bit = button, in the order A B X Y LB RB Back Start Guide LS RS Up Right Down Left */
    uint32_t stick; /* directions the stick is over in */
} mpl_pads;
/* The buttons that changed since the last call, as bits; mpl_pads.held says which way. */
uint32_t mpl_pads_poll(mpl_pads* pads);
uint32_t mpl_pads_step(mpl_pads* pads, uint32_t buttons, float x, float y); /* with these for the gamepads' */

/* ---- Frames ----------------------------------------------------------------------------------------------------------------------------------------------- */

/* A frame: mpl_frame_begin, events, mpl_frame_delta, the host's work, mpl_frame_end. Zeroed to begin with, but for most_delta. */
typedef struct mpl_frames {
    int64_t last;     /* when the delta was measured */
    int64_t begun;
    float most_delta; /* seconds; a stall is one step of this length, not a leap */
    int32_t started;
} mpl_frames;
int32_t mpl_frame_begin(mpl_frames* f, const mpl_window* w); /* 0: the window should close */
float mpl_frame_delta(mpl_frames* f);                        /* seconds since the last one */
/* Shows the frame, then sleeps until it has taken `budget`; 0 = does not. */
void mpl_frame_end(mpl_frames* f, mpl_window* w, int64_t budget);

float mpl_frame_step(mpl_frames* f, int64_t now); /* mpl_frame_delta at a time of the caller's */
/* What a frame may take, 0 = anything. vsync holds it to the monitor's rate by sleeping: the driver's own way halves the rate whenever a frame is
 * late. most_fps: 0 = no limit. */
int64_t mpl_frame_budget(int32_t vsync, int32_t refresh_hz, int32_t most_fps);
int64_t mpl_frame_rest(int64_t budget, int64_t taken); /* how long mpl_frame_end sleeps: not for less than a millisecond */

/* Rules of windows, for tests. */
double mpl_scale(int32_t pixels, int32_t units);
int64_t mpl_overlap(const int32_t window[4], const int32_t monitor[4]); /* x y width height */

#ifdef __cplusplus
}
#endif
