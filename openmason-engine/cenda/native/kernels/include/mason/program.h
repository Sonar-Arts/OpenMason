/* Mason shader programs (mpr_*, OpenMason #219): GLSL sources with their includes spliced in, programs, and uniforms by
 * name. Every GL program of the engine is compiled and linked here: a host's own, those of the engine's passes and the
 * editor's. Consumed by Java via FFM (com.openmason.engine.rendering.shaders).
 *
 *  1. SOURCES (mpr_source, no GL). A line whose first word is `#include "/path"` is replaced by that file, which may
 *     include others; a file included twice lands twice, one that includes itself is an error. The host reads the files,
 *     wherever they are:
 *         mpr_source* s = mpr_source_create("/shaders/world/world.frag");
 *         while ((path = mpr_source_wants(s)) != NULL) mpr_source_give(s, path, bytes, size);
 *         text = mpr_source_text(s, &size);
 *     The text is the files' own, byte for byte, with nothing added: no #line, no guard.
 *  2. PROGRAMS. Compile stages, link them. The library remembers which file and line every line of every text it spliced
 *     came from, so mpr_last_error says `/shaders/world/world.frag:57:` before what the driver says about line 1203. It
 *     recognises runs of such lines, so a host may put its own between them or build a source from several.
 *  3. UNIFORMS go to the program in use, as in GL. mpr_uniform_location says -1 for a name the program does not have, which
 *     the setters ignore as GL does: whether that is an error is the host's to say.
 *
 * Contract notes:
 *  - Lives in libcenda_kernels with its OWN handshake (mpr_abi_version). GL 3.3 from cx_gl_load; compute stages need 4.3.
 *  - A source is for one thread at a time, and any thread. Programs and uniforms are for the GL thread.
 *  - Data passed in is copied before a call returns. Text returned lives until its source changes or goes; a path from
 *    mpr_source_wants until the next call on that source.
 *  - int32_t functions return MPR_OK or MPR_ERR_*; mpr_last_error, per thread, then says why. The setters return nothing
 *    and check nothing: they are called hundreds of times a frame.
 */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MPR_ABI_VERSION 1

enum {
    MPR_OK = 0,
    MPR_ERR_ARG = -1,
    MPR_ERR_SOURCE = -2, /* a cycle of includes, or an #include without a quoted path */
    MPR_ERR_SHADER = -3, /* the driver refused it */
    MPR_ERR_GL = -4,
    MPR_ERR_MEMORY = -5
};

int32_t mpr_abi_version(void);
const char* mpr_last_error(void);

/* ---- 1. Sources --------------------------------------------------------------------------------- */

typedef struct mpr_source mpr_source;

mpr_source* mpr_source_create(const char* path);
void mpr_source_destroy(mpr_source* source);
/* The next file it needs, in the order the text reads them. NULL when it has them all, or when it cannot be spliced:
 * mpr_source_text tells which. */
const char* mpr_source_wants(mpr_source* source);
/* The contents of a file, UTF-8. A path given twice keeps the last. */
int32_t mpr_source_give(mpr_source* source, const char* path, const char* text, int64_t size);
/* The spliced text, zero-terminated; `size` (may be NULL) gets its length. NULL when files are missing (MPR_ERR_ARG) or it
 * cannot be spliced (MPR_ERR_SOURCE): `why` (may be NULL) gets the code. */
const char* mpr_source_text(mpr_source* source, int64_t* size, int32_t* why);

/* ---- 2. Programs -------------------------------------------------------------------------------- */

enum { MPR_VERTEX = 0, MPR_FRAGMENT = 1, MPR_GEOMETRY = 2, MPR_COMPUTE = 3 };

/* Compiles a stage and returns its GL shader, or 0. */
uint32_t mpr_stage(int32_t kind, const char* text, int64_t size);
void mpr_stage_destroy(uint32_t stage);
/* An empty GL program, or 0. */
uint32_t mpr_program_create(void);
void mpr_program_destroy(uint32_t program);
/* Links the stages (0 ones are skipped). They are gone afterwards, linked or not. */
int32_t mpr_program_link(uint32_t program, const uint32_t* stages, int32_t count);
/* What the driver has against drawing with the program in the current GL state, or NULL. For the log: samplers that a host
 * sets right after linking are reported here too. */
const char* mpr_program_validate(uint32_t program);
/* 0: none. */
void mpr_program_use(uint32_t program);

/* ---- 3. Uniforms -------------------------------------------------------------------------------- */

int32_t mpr_uniform_location(uint32_t program, const char* name);

void mpr_uniform_int(int32_t location, int32_t v);
void mpr_uniform_float(int32_t location, float v);
void mpr_uniform_vec2(int32_t location, float x, float y);
void mpr_uniform_vec3(int32_t location, float x, float y, float z);
void mpr_uniform_vec4(int32_t location, float x, float y, float z, float w);
/* Column-major. */
void mpr_uniform_mat4(int32_t location, const float m[16]);

#ifdef __cplusplus
}
#endif
