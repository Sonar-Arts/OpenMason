/* Mason settings (mst_*): a host's player settings as typed values with defaults, ranges and choices, kept in
 * one JSON file, with every change recorded (OpenMason #138). Consumed by Java via FFM
 * (com.openmason.engine.settings.SettingsStore).
 *
 * The HOST declares its settings (mst_add) and knows what they mean; the store knows their types and rules:
 *
 *  1. RULES. Every value goes through the same rule wherever it comes from, a call or the file. A number is
 *     brought into its range and onto its step; a text that must be one of several choices and is not
 *     becomes the default. Such a value is ADJUSTED. One of the wrong type, or not finite, is REFUSED: the
 *     setting keeps what it has. mst_check_* asks beforehand and never adjusts: what a settings screen
 *     shows as a problem.
 *
 *  2. CHANGES. The store's revision goes up by one whenever a setting takes a different value, and each
 *     setting remembers the revision of its last change. A host tells its listeners by asking
 *     mst_changed(since) after a call that may have changed something, so a whole file lands before
 *     anyone hears of it.
 *
 *  3. THE FILE is one JSON object, a key per setting, in the order they were added. Reading takes each value
 *     by itself: a bad one is refused and reported (mst_problems) without harm to the others, a missing one or
 *     null leaves the setting alone. A key that is not a setting is ignored and not written again.
 *
 * THREADS. A store is used by one thread at a time; the host locks. Strings are UTF-8. */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MST_ABI_VERSION 1

enum {
    MST_OK = 0,
    MST_ERR_ARG = -1,     /* null pointer, unknown setting, wrong type of setting, a bad declaration */
    MST_ERR_VALUE = -2,   /* the value was refused (mst_set_*) or breaks the setting's rule (mst_check_*) */
    MST_ERR_MISSING = -3, /* there is no such file */
    MST_ERR_IO = -4,      /* the file could not be read or written */
    MST_ERR_DATA = -5,    /* the file is not JSON, or not an object */
    MST_ERR_ALLOC = -6    /* out of memory */
};

/* What mst_set_* did, or-ed; 0 = the setting already had this value. */
enum {
    MST_CHANGED = 1,
    MST_ADJUSTED = 2 /* the value was not taken as given */
};

enum {
    MST_BOOL = 0,
    MST_INT = 1,   /* 32 bits */
    MST_FLOAT = 2, /* 32 bits */
    MST_TEXT = 3,
    MST_LISTS = 4  /* named lists of texts, as JSON: {"name": ["text", ...], ...} */
};

/* mst_setting.flags */
enum {
    MST_IGNORE_CASE = 1,  /* TEXT: a choice is found in any (ASCII) case, and kept as declared */
    MST_REQUIRED = 2,     /* TEXT: a blank text becomes the default */
    MST_OPTIONAL = 4,     /* TEXT: a blank text means "none": kept as "", written as null */
    MST_OMIT_DEFAULT = 8, /* not written while it has its default */
    MST_RETIRED = 16      /* read, never written: an old key the host still converts */
};

typedef struct mst_store mst_store;

typedef struct mst_setting {
    const char* name;           /* its key in the file */
    int32_t type;               /* MST_BOOL ... */
    int32_t flags;
    double min;                 /* INT, FLOAT: the range; -INFINITY / INFINITY = open */
    double max;
    double step;                /* INT, FLOAT: values are min + n * step (n * step when min is open); 0 = any */
    double number;              /* default of BOOL (0 or 1), INT, FLOAT */
    const char* text;           /* default of TEXT, LISTS; NULL = "" / no lists */
    const char* const* choices; /* TEXT: the only values it takes */
    int32_t choice_count;       /* 0 = any text */
    int32_t reserved;
} mst_setting;

/* MST_ABI_VERSION of the loaded library. */
int32_t mst_abi_version(void);

/* Text of the last failure on THIS thread ("" if none). After mst_check_*, why the value is not acceptable, worded
 * to follow the setting's name: "must be between 30 and 260". Valid until the next mst_ call on this thread. */
const char* mst_last_error(void);

/* An empty store, or NULL when out of memory. */
mst_store* mst_create(void);
void mst_destroy(mst_store* store); /* NULL is ignored */

/* Declares a setting, which starts at its default (brought into its range). Returns its number, from 0 in the order
 * they are added, or an error. */
int32_t mst_add(mst_store* store, const mst_setting* setting);

/* The value of a BOOL, INT or FLOAT; 0 for anything else. */
double mst_number(const mst_store* store, int32_t setting);

/* The value of a TEXT or LISTS, valid until the setting changes; NULL for anything else. */
const char* mst_text(const mst_store* store, int32_t setting);

/* Sets a value: MST_CHANGED | MST_ADJUSTED, or an error. */
int32_t mst_set_number(mst_store* store, int32_t setting, double value);
int32_t mst_set_text(mst_store* store, int32_t setting, const char* value);

/* Back to the default: MST_CHANGED or 0. */
int32_t mst_reset(mst_store* store, int32_t setting);

/* MST_OK, or MST_ERR_VALUE with the reason in mst_last_error. A number between two steps is acceptable; a choice must
 * be spelled as declared. */
int32_t mst_check_number(const mst_store* store, int32_t setting, double value);
int32_t mst_check_text(const mst_store* store, int32_t setting, const char* value);

/* How many changes there have been. */
int64_t mst_revision(const mst_store* store);

/* The settings that changed after revision `since`, in their order: writes up to `capacity` numbers, returns how many
 * there are. */
int32_t mst_changed(const mst_store* store, int64_t since, int32_t* out, int32_t capacity);

/* Reads JSON text of `length` bytes, or a file. Returns the number of values refused or out of range, or an error:
 * nothing has changed then (unless memory ran out halfway, which mst_changed shows). */
int32_t mst_read(mst_store* store, const char* json, int64_t length);
int32_t mst_load(mst_store* store, const char* path);

/* What the last mst_read / mst_load found wrong, a line each ("" if nothing). Valid until the next one. */
const char* mst_problems(const mst_store* store);

/* The settings as JSON text, valid until the next call; NULL when out of memory. */
const char* mst_write(mst_store* store);

/* Writes them to a file: beside it first, then in its place, so a crash leaves the old file or the new one. */
int32_t mst_save(mst_store* store, const char* path);

#ifdef __cplusplus
}
#endif
