/* Mason input (mip_*): bindings of keys and controller buttons to a host's actions, the edges of held keys, and
 * the mouse buttons that are down (OpenMason #221). No window: mason/platform.h has the events and the held keys of one.
 * Consumed by Java via FFM (com.openmason.engine.input).
 *
 *  - KEYS, buttons, actions and modifiers have GLFW's numbers everywhere: a key is 0..348, or -1 for one GLFW does not know.
 *  - A MAP binds each of a host's actions, in the order they are matched, to key chords and controller buttons. A chord asks for
 *    exactly its modifiers (Shift+Tab is not Tab) or takes any; Caps and Num Lock never count. In text a chord is
 *    "key:<key>" (any modifiers) or "key:<key>+<modifiers>", those being shift, ctrl, alt and super joined by "+", or
 *    "exact" for none; a controller button is "pad:<button>".
 *  - KEY EDGES tell the poll on which a key went down. A host asks for the same keys every frame.
 *  - MOUSE BUTTONS remembers which are down, until the host wants to forget it.
 *
 * THREADS. A map may be read from any thread while nobody changes it; everything else belongs to one thread.
 * Strings are UTF-8. */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MIP_ABI_VERSION 1

enum { MIP_RELEASE = 0, MIP_PRESS = 1, MIP_REPEAT = 2 };
enum { MIP_KEY_COUNT = 349, MIP_BUTTON_COUNT = 8 };
enum {
    MIP_MOD_SHIFT = 1,
    MIP_MOD_CONTROL = 2,
    MIP_MOD_ALT = 4,
    MIP_MOD_SUPER = 8,
    MIP_MODIFIERS = 15, /* those that count; 16 and 32 are Caps and Num Lock */
    MIP_ANY_MODIFIERS = -1
};
enum {
    MIP_OK = 0,
    MIP_ERR_ARG = -1,  /* null pointer, no such action */
    MIP_ERR_ALLOC = -2
};

int32_t mip_abi_version(void);

/* ---- Bindings ---------------------------------------------------------------------------------------------------------- */

typedef struct mip_map mip_map;
typedef struct mip_chord {
    int32_t key;
    int32_t modifiers; /* MIP_MOD_* or MIP_ANY_MODIFIERS; the bits of locks are dropped */
} mip_chord;

/* A map of `count` actions with nothing bound, in the order they are matched. ids: a name for each. NULL when two are the same. */
mip_map* mip_map_create(const char* const* ids, int32_t count);
mip_map* mip_map_copy(const mip_map* map);
void mip_map_destroy(mip_map* map);

/* Binds an action to exactly these; none unbinds it. */
int32_t mip_map_set_keys(mip_map* map, int32_t action, const mip_chord* chords, int32_t count);
int32_t mip_map_set_buttons(mip_map* map, int32_t action, const int32_t* buttons, int32_t count);
/* What it is bound to: writes up to `capacity`, returns how many there are. */
int32_t mip_map_keys(const mip_map* map, int32_t action, mip_chord* out, int32_t capacity);
int32_t mip_map_buttons(const mip_map* map, int32_t action, int32_t* out, int32_t capacity);

/* The action that a key with these modifiers held, or a controller button, triggers; -1 for none. A chord that asks for exactly
 * these modifiers wins over those that take any; among the latter the first action does. */
int32_t mip_map_for_key(const mip_map* map, int32_t key, int32_t modifiers);
int32_t mip_map_for_button(const mip_map* map, int32_t button);

/* An action's bindings as text, each ended by a line feed; valid until the thread's next call. */
const char* mip_map_text(const mip_map* map, int32_t action);
/* Binds the action named `id` to what such a text says. Entries that make no sense are skipped, and if none does the action keeps
 * what it has, as does an unknown id: settings of an older build never unbind anything. An empty text unbinds. */
int32_t mip_map_read(mip_map* map, const char* id, const char* text);

int32_t mip_map_equal(const mip_map* a, const mip_map* b); /* 1: same bindings */

/* ---- Edges of held keys ---------------------------------------------------------------------------------------------------- */

typedef struct mip_keys mip_keys;
/* Whether another layer has a key now (a text field that is being typed into): it then reads as up, and its press is spent, so that
 * it does not count once the layer lets go of it. */
typedef int32_t (*mip_key_mask)(void* user, int32_t key);

/* held: MIP_KEY_COUNT bytes, 1 = down, read at every question (mpl_window_keys); they outlive this. mask: NULL = none. */
mip_keys* mip_keys_create(const uint8_t* held, mip_key_mask mask, void* user);
void mip_keys_destroy(mip_keys* keys);

int32_t mip_key_pressed(mip_keys* keys, int32_t key); /* 1 on the poll where it goes down */
int32_t mip_key_down(const mip_keys* keys, int32_t key);
void mip_key_forget(mip_keys* keys, int32_t key); /* a key that is still held counts as pressed again */

/* The same for any key bound to an action. Modifiers do not matter here. */
int32_t mip_action_pressed(mip_keys* keys, const mip_map* map, int32_t action);
int32_t mip_action_down(const mip_keys* keys, const mip_map* map, int32_t action);
void mip_action_forget(mip_keys* keys, const mip_map* map, int32_t action);

/* ---- Mouse buttons ------------------------------------------------------------------------------------------------------------- */

/* The host's memory, zeroed to begin with. 1 = down. */
typedef struct mip_buttons {
    uint8_t down[MIP_BUTTON_COUNT];
} mip_buttons;

void mip_buttons_event(mip_buttons* b, int32_t button, int32_t action);
void mip_buttons_clear(mip_buttons* b); /* none is down: what a menu was clicked with is not for the world behind it */

#ifdef __cplusplus
}
#endif
