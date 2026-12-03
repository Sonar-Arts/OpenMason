/* Cenda render (cx_*): the engine's native OpenGL passes, consumed by Java via FFM
 * (com.openmason.engine.rendering.CendaRender). The first GL code in Cenda: the physically
 * based sky's look-up tables (Hillaire, EGSR 2020) and the final tone-map pass, moved here
 * from Java under the Java feature freeze (OpenMason 21a677e2 had added them in Java).
 *
 * Contract notes:
 *  - Lives in libcenda_kernels with its OWN handshake (cx_abi_version).
 *  - GL: Cenda links no GL library. cx_gl_load takes the host's proc-address function
 *    (GLFW's glfwGetProcAddress) and resolves every entry point it needs through it, on a thread
 *    whose GL 3.3 core context is current. Until it succeeds, every call that touches GL fails
 *    with CX_ERR_GL, so a headless process (a server, CI) loads the library without a context.
 *    The table is process-wide: load it again after switching to a context of another driver.
 *  - Threading: GL calls only on the thread whose context is current. Handles are used by that
 *    thread only. cx_last_error is per thread.
 *  - Shaders: the caller passes GLSL source text with its #include lines already resolved (the
 *    engine's GLSL lives in engine-core's resources and is shared with Java-drawn shaders, such
 *    as sky.frag, that include the same files).
 *  - GL state: every call restores the GL state it changes, except where noted
 *    (cx_tonemap_draw, which documents what it leaves).
 *  - Errors: functions returning a pointer return NULL on failure, functions returning an
 *    integer return a negative CX_ERR_* code; cx_last_error then describes the failure.
 */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CX_ABI_VERSION 1

enum {
    CX_OK = 0,
    CX_ERR_ARG = -1,    /* bad argument (null handle, null source, out-of-range value) */
    CX_ERR_GL = -2,     /* GL not loaded, an entry point missing, or a GL object failed */
    CX_ERR_SHADER = -3, /* a shader failed to compile or a program to link (log in cx_last_error) */
    CX_ERR_ALLOC = -4   /* out of memory */
};

/* CX_ABI_VERSION of the loaded library. */
int32_t cx_abi_version(void);

/* Text of the last failure on THIS thread ("" if none). Valid until the next cx_ call on this
 * thread. */
const char* cx_last_error(void);

/* ---------------------------------------------------------------------------------------------
 * GL loading
 * ------------------------------------------------------------------------------------------- */

/* GLFW's GLFWglproc / glfwGetProcAddress shapes. */
typedef void (*cx_gl_proc)(void);
typedef cx_gl_proc (*cx_gl_get_proc)(const char* name);

/* Resolves every GL 3.3 entry point Cenda's passes use through `get_proc`. Call with the
 * context current. Returns CX_OK, CX_ERR_ARG (null), or CX_ERR_GL naming the first missing
 * entry point (the previous table, if any, is kept then). */
int32_t cx_gl_load(cx_gl_get_proc get_proc);

/* 1 once cx_gl_load has succeeded in this process, else 0. */
int32_t cx_gl_loaded(void);

/* ---------------------------------------------------------------------------------------------
 * Atmosphere (Hillaire 2020): its settings and look-up tables
 * ------------------------------------------------------------------------------------------- */

/* A planet's atmosphere. Distances in kilometres, coefficients per kilometre.
 * rayleigh_*: air molecules (scattering only); mie_*: aerosols; ozone_*: absorption in a tent
 * `ozone_width` wide centred `ozone_center` km up (what keeps the zenith blue through the blue
 * hour); ground_albedo: the ground's diffuse reflectance, for the light it bounces into the sky. */
typedef struct cx_atmosphere_settings {
    float bottom_radius;
    float top_radius;
    float rayleigh_scattering[3];
    float rayleigh_scale_height;
    float mie_scattering[3];
    float mie_absorption[3];
    float mie_scale_height;
    float mie_g; /* Cornette-Shanks phase asymmetry: forward-scattering near 1 */
    float ozone_absorption[3];
    float ozone_center;
    float ozone_width;
    float ground_albedo[3];
} cx_atmosphere_settings;

/* The Earth, as Hillaire 2020 and Unreal Engine's sky atmosphere default to: radii 6360 / 6460
 * km; Rayleigh (5.802, 13.558, 33.1)e-3/km, scale height 8 km; Mie scattering 3.996e-3/km and
 * absorption 4.4e-3/km, scale height 1.2 km, g = 0.8; ozone absorption (0.650, 1.881,
 * 0.085)e-3/km in a tent 30 km wide centred at 25 km; ground albedo 0.3. Returns CX_OK or
 * CX_ERR_ARG (null). */
int32_t cx_atmosphere_settings_earth(cx_atmosphere_settings* out);

typedef struct cx_atmosphere cx_atmosphere;

/* Table sizes (texels). Transmittance and multiple scattering depend only on the settings;
 * the two sky views (one lit by the sun, one by the moon) follow the lights and the viewer. */
#define CX_TRANSMITTANCE_WIDTH 256
#define CX_TRANSMITTANCE_HEIGHT 64
#define CX_MULTISCATTER_SIZE 32
#define CX_SKYVIEW_WIDTH 192
#define CX_SKYVIEW_HEIGHT 108

/* Compiles the three table passes (each with `fullscreen_vert`, a fullscreen triangle at
 * attribute 0 writing vUv) and creates the four RGBA32F tables. Starts with the Earth's
 * settings; the tables are drawn on the first cx_atmosphere_update. Needs GL. */
cx_atmosphere* cx_atmosphere_create(const char* fullscreen_vert, const char* transmittance_frag,
                                    const char* multiscatter_frag, const char* skyview_frag);

/* Replaces the settings (copied). The settings-only tables are redrawn on the next update when
 * they differ. Returns CX_OK or CX_ERR_ARG (null, or radii not 0 < bottom < top). No GL. */
int32_t cx_atmosphere_set_settings(cx_atmosphere* a, const cx_atmosphere_settings* settings);

/* Copies the current settings into `out`. Returns CX_OK or CX_ERR_ARG. No GL. */
int32_t cx_atmosphere_get_settings(const cx_atmosphere* a, cx_atmosphere_settings* out);

/* Brings the tables up to date for this frame: transmittance and multiple scattering when the
 * settings changed (or were never drawn), the sun's and the moon's sky views always.
 * sun_dir_y / moon_dir_y: the lights' directions' up components (zenith cosines);
 * view_altitude_km: the eye's height above the planet's surface (clamped to at least 1 m).
 * Returns CX_OK, CX_ERR_ARG or CX_ERR_GL. */
int32_t cx_atmosphere_update(cx_atmosphere* a, float sun_dir_y, float moon_dir_y, float view_altitude_km);

/* The tables' GL texture names: [0] transmittance, [1] sun sky view, [2] moon sky view,
 * [3] multiple scattering. Returns CX_OK or CX_ERR_ARG. */
int32_t cx_atmosphere_textures(const cx_atmosphere* a, uint32_t out[4]);

/* The viewer's distance from the planet's centre the last update used, km (0 before any). */
float cx_atmosphere_view_height(const cx_atmosphere* a);

/* Readies the bound program `program` (it must be current: glUseProgram) to sample the sky:
 * sets the atmosphere.glsl uniforms (uBottomRadius ... uGroundAlbedo), `viewHeight`, and the
 * samplers `transmittanceLut`, `sunSkyView` and `moonSkyView` on texture units first_unit,
 * first_unit + 1 and first_unit + 2, binding the tables there. The bindings those units held,
 * and the active unit, are kept for cx_atmosphere_unbind. Uniforms the program lacks are
 * skipped. Returns CX_OK, CX_ERR_ARG (null, program 0, first_unit < 0) or CX_ERR_GL. */
int32_t cx_atmosphere_bind(cx_atmosphere* a, uint32_t program, int32_t first_unit);

/* Restores the texture bindings and active unit cx_atmosphere_bind replaced. A no-op without a
 * bind before it. Returns CX_OK, CX_ERR_ARG or CX_ERR_GL. */
int32_t cx_atmosphere_unbind(cx_atmosphere* a);

/* Deletes the programs, tables and the triangle. Needs the context current. NULL is ignored. */
void cx_atmosphere_destroy(cx_atmosphere* a);

/* ---------------------------------------------------------------------------------------------
 * Tone map: the final pass, HDR scene -> display
 * ------------------------------------------------------------------------------------------- */

typedef struct cx_tonemap cx_tonemap;

/* Compiles the pass: `vert` a fullscreen triangle at attribute 0 writing vUv, `frag` declaring
 * `sampler2D sceneColor`, `float exposure`, `float nightAdaptation`. Needs GL. */
cx_tonemap* cx_tonemap_create(const char* vert, const char* frag);

/* Draws `scene_texture` into the bound draw framebuffer (with its current viewport) through the
 * pass. Leaves: depth test off, depth writes off, blending off, texture unit 0 active with no
 * 2D texture bound, no program, no vertex array (the host's post-pass contract restores the
 * rest). Returns CX_OK, CX_ERR_ARG or CX_ERR_GL. */
int32_t cx_tonemap_draw(cx_tonemap* t, uint32_t scene_texture, float exposure, float night_adaptation);

/* Deletes the program and the triangle. Needs the context current. NULL is ignored. */
void cx_tonemap_destroy(cx_tonemap* t);

#ifdef __cplusplus
}
#endif
