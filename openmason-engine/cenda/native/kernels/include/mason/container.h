/* Mason asset containers (mct_*): a game's own files for objects, textures and entities, read as the game describes them
 * (OpenMason #222). The description is data: JSON with the fields a plugin has in `assetContainers` (openmason-engine/docs/plugins.md,
 * "Asset containers"), so the running game reads what the editor writes, with the same code (omformat/container.hpp, which C++ hosts use).
 *
 * A file never changes once it is open, so any number of threads may read it. What a function points to belongs to the file. Strings are
 * UTF-8, and NULL where the file says nothing. mct_last_error is the calling thread's. */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MCT_ABI_VERSION 1

int32_t mct_abi_version(void);
const char* mct_last_error(void);

typedef struct mct_format mct_format;
typedef struct mct_file mct_file;

/* NULL when the description breaks a rule. Fields of the editor's (menus, tabs, ..) may be in it. */
mct_format* mct_format_read(const char* json);
void mct_format_destroy(mct_format* format);

/* Everything the manifest names must be there and have the checksum it says. Without: a wrong checksum is a note, and an entry that is
 * missing is left out where the file makes sense without it. */
enum { MCT_STRICT = 1 };

/* `name` is what messages call the file. NULL when it cannot be read. The bytes and the format may go afterwards. */
mct_file* mct_open(const mct_format* format, const uint8_t* bytes, int64_t size, const char* name, uint32_t flags);
void mct_close(mct_file* file);

typedef struct mct_info {
    const char* id;
    const char* name;
    const char* type;           /* as the file says it */
    const char* notes;          /* what is wrong with it, a line each; NULL = nothing */
    const uint8_t* content;     /* the .omo or .omt it is about */
    int64_t content_size;
    const uint8_t* mesh;        /* the .omo made of its picture, or NULL */
    int64_t mesh_size;
    const uint8_t* character;   /* an .omchar, or NULL */
    int64_t character_size;
    int32_t is_model;           /* 0: content is an .omt */
    int32_t default_state;      /* the state whose content is the file's; -1: it has none */
    int32_t states, variants, sounds, fx;
} mct_info;
int32_t mct_get(const mct_file* file, mct_info* out);

/* All of these: 0, or -1 for an index that is not there. */

typedef struct mct_state {
    const char* name;
    const uint8_t* content;     /* its own, or for a file without a default state what stands in for the file's: NULL = nothing does */
    int64_t content_size;
    const uint8_t* mesh;        /* made of its picture, or NULL */
    int64_t mesh_size;
    const uint8_t* clip;        /* an .omanim, or NULL */
    int64_t clip_size;
    const char* clip_name;      /* this and the rest as the manifest has them */
    float clip_seconds;
    float clip_fps;
    int32_t clip_loops;
    int32_t reserved;
} mct_state;
int32_t mct_state_get(const mct_file* file, int32_t index, mct_state* out);

typedef struct mct_variant {
    const char* name;
    const uint8_t* model;       /* NULL = the file's */
    int64_t model_size;
} mct_variant;
int32_t mct_variant_get(const mct_file* file, int32_t index, mct_variant* out);

/* A sample for an event: in the file, or a resource of the game's. */
typedef struct mct_sound {
    const char* event;
    const char* entry;          /* its name in the file; NULL = it is a resource */
    const char* checksum;       /* of the sample, as the manifest has it */
    const char* resource;
    const uint8_t* sample;
    int64_t sample_size;
    float volume;
    float pitch_min, pitch_max;
    int32_t variation;          /* 0: always played as it is */
} mct_sound;
int32_t mct_sound_get(const mct_file* file, int32_t index, mct_sound* out);

/* An FX that plays on an event, and the values its parameters get. */
typedef struct mct_fx {
    const char* event;
    const char* fx;
    float offset[3];
    int32_t tint;               /* 1: with the colour of the asset's picture */
    int32_t parameters;
    int32_t reserved;
} mct_fx;
int32_t mct_fx_get(const mct_file* file, int32_t index, mct_fx* out);

typedef struct mct_fx_parameter {
    const char* name;
    float value[4];
    int32_t components;         /* 1, 3 or 4 */
    int32_t reserved;
} mct_fx_parameter;
int32_t mct_fx_parameter_get(const mct_file* file, int32_t fx, int32_t index, mct_fx_parameter* out);

/* The manifest's value at a JSON pointer ("" = all of it), as JSON; what older files have elsewhere is where the description gathers
 * it. NULL when nothing is there. */
const char* mct_json(const mct_file* file, const char* pointer);

#ifdef __cplusplus
}
#endif
