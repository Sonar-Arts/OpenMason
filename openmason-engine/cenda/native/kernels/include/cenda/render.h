/* Cenda render (cx_*): the engine's native OpenGL passes, consumed by Java via FFM
 * (com.openmason.engine.rendering.CendaRender). The first GL code in Cenda: the physically
 * based sky's look-up tables (Hillaire, EGSR 2020) and the final tone-map pass, moved here
 * from Java under the Java feature freeze (OpenMason 21a677e2 had added them in Java).
 * ABI 2 adds the water passes (OpenMason #124): cx_water_*, a single-layer water surface that
 * refracts and reflects the scene behind it, and cx_underwater_*, the water volume seen from
 * inside. ABI 4 adds the volumetrics pass (OpenMason #112): cx_volume_*, a ray-marched
 * participating medium (clouds, fog banks, smoke) whose density is the host's GLSL and whose
 * light comes from a baked light volume. ABI 5 adds the post stack (OpenMason #127): cx_post_*,
 * the final pass grown into bloom, a selectable tone curve (ACES or AgX), colour grading
 * (lift/gamma/gain, saturation, a 3D LUT), screen-space ambient occlusion that takes away only
 * the ambient light the host captured, and FXAA; and cx_godrays_*, the screen-space sun shafts
 * (ported from the Java engine's GodRaysEffect). ABI 6 grows the post stack's anti-aliasing:
 * SMAA 1x (Jimenez et al.'s reference shader, its search and area textures built into the
 * library) and TAA (sub-pixel jitter the host applies to its projection through cx_post_jitter,
 * depth reprojection, history clipped to the current neighbourhood); cx_post_settings,
 * cx_post_sources and cx_post_frame grew for them. ABI 7 lets a host that already holds copies
 * of the scene hand them to the passes that shade from one (OpenMason #132, the frame graph's
 * copies: mason/frame.h): cx_water_set_scene, cx_underwater_set_scene, cx_volume_set_scene.
 * ABI 9 curves the volumetrics pass's slab (cx_volume_frame.curve). ABI 10 tells it where the scene dissolves into
 * the sky (cx_volume_frame.dissolve_start).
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
 *  - GL state: every call restores the GL state it changes, except where noted. The state guard
 *    (mason/gl_state.h) checks it.
 *  - Errors: functions returning a pointer return NULL on failure, functions returning an
 *    integer return a negative CX_ERR_* code; cx_last_error then describes the failure.
 */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CX_ABI_VERSION 10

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

/* ---------------------------------------------------------------------------------------------
 * Water: a single-layer surface that refracts and reflects the scene (OpenMason #124)
 * ------------------------------------------------------------------------------------------- */

/* The pass brackets the host's own draws of its water meshes:
 *
 *     cx_water_begin(w, program, &frame);      // copies the scene, sets state + uniforms, DEPTH stage
 *     ... draw every water mesh ...            // nearest surface into the depth buffer, no colour
 *     cx_water_stage(w, CX_WATER_STAGE_COLOR);
 *     ... draw every water mesh again ...      // exactly one water layer is shaded
 *     cx_water_end(w);                         // restores the GL state
 *
 * `program` is the host's linked water program (the engine's water GLSL, with or without host
 * hooks spliced in); the pass sets the uniforms listed below on it and skips the ones it lacks.
 * The surface is shaded OPAQUE: the fragment stage reads a copy of the scene's colour and
 * depth, taken by cx_water_begin from the bound draw framebuffer, and composes what is seen
 * through the water (refraction, absorption by thickness, caustics) with what it mirrors
 * (screen-space reflection, the sky, the sun's glitter). Blending is off during the pass.
 *
 * Uniforms set by cx_water_begin (all optional in the program):
 *   mat4 uProjection, uView, uInvProjection     vec4 uViewport (x, y, width, height)
 *   vec3 uCameraPos (render space)              vec3 uRenderOrigin (origin mod pattern_period)
 *   float uTime                                 bool uWavesEnabled, uUnderwater, uFogSpherical
 *   float uWaveFadeEnd                          int uWaveCount
 *   vec4 uWave[8] (dir.x * k, dir.z * k, amplitude, speed)       float uWavePhase[8]
 *   vec3 uSunDirection, uSunColor               float uAmbientLight
 *   vec3 uSkyHorizon, uSkyZenith                vec3 uFogColor; float uFogStart, uFogEnd
 *   vec3 uUnderwaterColor                       sampler2D uSceneDepth, uSceneColor
 *   float uLodFade (1 at begin; cx_water_fade)  vec3 uAbsorption, uScatterColor
 *   float uScatterDensity, uScatterSun          float uF0, uEta
 *   vec2 uRoughness (near, far)                 float uSunSpecular
 *   float uRefractionStrength, uReflectionStrength
 *   int uSsrSteps; float uSsrDistance           vec4 uDetail (scale, strength, speed, fade distance)
 *   vec3 uFoamColor; vec2 uFoam (depth, strength)
 *   vec3 uCaustics (strength, scale, depth)     float uPatternPeriod
 * and by cx_water_begin / cx_water_stage: bool uDepthOnly (the DEPTH stage: only coverage matters). */

#define CX_WATER_MAX_WAVES 8

/* One directional sine wave of the surface: height += amplitude * sin(dot(xz, dir) * wavenumber
 * + time * speed). `dir` is a unit vector on the ground plane; wavenumber is radians per block,
 * speed radians per second, amplitude blocks. */
typedef struct cx_water_wave {
    float dir_x;
    float dir_z;
    float wavenumber;
    float amplitude;
    float speed;
} cx_water_wave;

/* The water's look: all of it data the host owns (a game's ocean, a swamp, lava-like fluids).
 * Colours are in the scene's working space (what the host's other shaders write). */
typedef struct cx_water_settings {
    int32_t wave_count; /* 0 .. CX_WATER_MAX_WAVES */
    cx_water_wave waves[CX_WATER_MAX_WAVES];
    float absorption[3];       /* extinction per block of water crossed, per channel (red dies first) */
    float scatter_color[3];    /* the light deep water scatters back: its body colour */
    float scatter_density;     /* how fast the body colour builds up, per block of water crossed */
    float scatter_sun;         /* forward scatter through wave crests toward a low sun (0 = none) */
    float ior;                 /* index of refraction, >= 1 (water 1.333) */
    float roughness;           /* microfacet roughness of the sun's highlight up close, (0, 1] */
    float far_roughness;       /* ... and far away, where the ripples are below a pixel */
    float sun_specular;        /* the sun's radiance in the highlight, relative to its diffuse colour */
    float refraction_strength; /* how far ripples bend the scene behind, in screen heights per unit slope */
    float reflection_strength; /* 0 = no mirror, 1 = Fresnel's full share */
    int32_t ssr_steps;         /* screen-space reflection march steps, 0 .. 64 (0 = the sky only) */
    float ssr_distance;        /* how far a reflection ray is marched, blocks */
    float detail_scale;        /* ripple lattice cells per block */
    float detail_strength;     /* ripple slope */
    float detail_speed;        /* ripple drift, lattice cells per second */
    float detail_fade;         /* distance (blocks) by which ripples have faded out */
    float foam_color[3];
    float foam_depth;          /* water thinner than this (blocks) carries shore foam */
    float foam_strength;       /* 0 = none */
    float caustics_strength;   /* light the surface focuses on the bed, relative to the bed's own (0 = none) */
    float caustics_scale;      /* caustic cells per block */
    float caustics_depth;      /* depth (blocks) by which caustics have faded out */
    float pattern_period;      /* the procedural patterns repeat every this many blocks (> 0) */
} cx_water_settings;

/* Clear temperate sea water: five waves (0.055 .. 0.015 blocks), absorption (0.45, 0.09, 0.06),
 * a blue body colour, ior 1.333, roughness 0.07 near / 0.30 far, 24 reflection steps over 96
 * blocks, light foam and caustics, period 4096. Returns CX_OK or CX_ERR_ARG (null). No GL. */
int32_t cx_water_settings_default(cx_water_settings* out);

/* Per-wave phase of an exact int64 render origin: (ox * dir_x + oz * dir_z) * wavenumber modulo
 * 2 pi, in double, so the wave lattice stays anchored to the world at any coordinate while the
 * shader only sees render-space positions. Writes wave_count values (the rest 0). Returns CX_OK
 * or CX_ERR_ARG. No GL. */
int32_t cx_water_wave_phases(const cx_water_settings* settings, int64_t origin_x, int64_t origin_z,
                             float out[CX_WATER_MAX_WAVES]);

/* The waves' displacement of the surface at world (x, z) at `time`, blocks: what the vertex
 * stage adds before it clamps a cell's surface (for buoyancy, floating FX, tests). 0 for a null
 * or invalid settings. No GL. */
float cx_water_wave_height(const cx_water_settings* settings, double x, double z, float time);

enum {
    CX_WATER_WAVES = 1,         /* animate: displace the surface, drift the ripples */
    CX_WATER_UNDERWATER = 2,    /* the eye is inside the water */
    CX_WATER_FOG_SPHERICAL = 4  /* default fog measures a sphere around the eye, not a cylinder */
};

/* One frame's view of the water. Matrices are column-major (OpenGL). */
typedef struct cx_water_frame {
    int64_t origin[3];        /* the render origin, blocks: render space = world - origin */
    float projection[16];
    float view[16];           /* render space -> eye space */
    float camera[3];          /* the eye, render space */
    float time;               /* seconds */
    float sun_direction[3];   /* toward the key light (sun, or the moon at night), unit */
    float sun_color[3];       /* its colour x strength */
    float ambient;            /* ambient light level, 0 .. 1 */
    float sky_horizon[3];     /* the default reflected sky (hosts with a sky hook ignore these) */
    float sky_zenith[3];
    float fog_color[3];       /* the default distance fog (hosts with a fog hook ignore these) */
    float fog_start;
    float fog_end;            /* <= fog_start disables */
    float underwater_color[3]; /* what the underside mirrors past the critical angle: the murk */
    float wave_fade_end;      /* distance (blocks) by which the waves have flattened; 0 = never */
    int32_t flags;            /* CX_WATER_* */
    int32_t scene_depth_unit; /* texture units the scene copies are bound on during the pass */
    int32_t scene_color_unit;
    int32_t reserved;         /* 0 */
} cx_water_frame;

enum {
    CX_WATER_STAGE_DEPTH = 0, /* colour writes off, depth writes on */
    CX_WATER_STAGE_COLOR = 1  /* colour writes on, depth writes off, depth test LEQUAL */
};

typedef struct cx_water cx_water;

/* Creates the pass with the default settings. Its scene copies are allocated on the first
 * cx_water_begin. Needs GL. */
cx_water* cx_water_create(void);

/* Replaces the settings (copied). Returns CX_OK or CX_ERR_ARG (null, wave_count or ssr_steps out
 * of range, ior < 1, pattern_period <= 0, a roughness outside (0, 1], a non-finite value). No GL. */
int32_t cx_water_set_settings(cx_water* w, const cx_water_settings* settings);

/* Copies the current settings into `out`. Returns CX_OK or CX_ERR_ARG. No GL. */
int32_t cx_water_get_settings(const cx_water* w, cx_water_settings* out);

/* Starts the pass in the DEPTH stage: copies the bound draw framebuffer's colour and depth
 * (its viewport rectangle) into the pass's textures, binds them on the frame's two units, makes
 * `program` current and sets the uniforms above. GL state during the pass: depth test LEQUAL,
 * no face culling (the surface is seen from below too), no blending, polygon offset (-1, -1) so
 * faces coplanar with cutout geometry do not z-fight. Returns CX_OK, CX_ERR_ARG (null, program 0,
 * a pass already begun, bad units) or CX_ERR_GL. */
int32_t cx_water_begin(cx_water* w, uint32_t program, const cx_water_frame* frame);

/* Switches the stage between the host's two rounds of draws. Returns CX_OK, CX_ERR_ARG (null,
 * unknown stage, no pass begun) or CX_ERR_GL. */
int32_t cx_water_stage(cx_water* w, int32_t stage);

/* Sets uLodFade for the draws that follow: 1 = solid, below 1 = a screen-door dissolve (LOD
 * handover). Returns CX_OK, CX_ERR_ARG (null, no pass begun) or CX_ERR_GL. */
int32_t cx_water_fade(cx_water* w, float fade);

/* Ends the pass: restores every piece of GL state cx_water_begin changed (the program, the two
 * texture units, the active unit, depth test/func/mask, culling, blending, colour mask, polygon
 * offset). What the host's draws bound in between (vertex array, buffers, textures on other units)
 * stays as they left it. The depth buffer keeps the nearest water surface, so what draws next is occluded by
 * water in front of it. Returns CX_OK, CX_ERR_ARG (null, no pass begun) or CX_ERR_GL. */
int32_t cx_water_end(cx_water* w);

/* The pass's scene copies' GL texture names: [0] depth, [1] colour (0 before the first begin).
 * Returns CX_OK or CX_ERR_ARG. */
int32_t cx_water_textures(const cx_water* w, uint32_t out[2]);

/* ABI 7. The HOST's copies of the scene's depth and colour (2D textures of the viewport's size,
 * texel 0,0 = its corner), used from the next cx_water_begin instead of copies of the pass's own,
 * which it frees. They must match the scene at every begin. 0, 0 returns to its own. Returns
 * CX_OK or CX_ERR_ARG (null, only one of them, inside a pass). No GL. */
int32_t cx_water_set_scene(cx_water* w, uint32_t depth, uint32_t color);

/* Deletes the copies and their framebuffers. Needs the context current. NULL is ignored. */
void cx_water_destroy(cx_water* w);

/* ---------------------------------------------------------------------------------------------
 * Underwater: the water volume seen from inside it (OpenMason #124)
 * ------------------------------------------------------------------------------------------- */

/* One full-screen pass over the finished scene while the eye is under a water surface. From the
 * scene's depth it gives every pixel what the water between it and the eye does to its light:
 *   - extinction, per channel, along the eye ray (red dies within a few blocks, blue carries);
 *   - in-scattered light, integrated in closed form along the ray: daylight falls off with depth
 *     below the surface, so the water is bright looking up and dark looking down, and darker
 *     the deeper the eye is;
 *   - caustics on whatever lies under the surface (the bed, walls, creatures);
 *   - shafts of sunlight through the rippled surface, marched along the ray;
 *   - a slow wobble of the image.
 * The part of a ray above the surface (through Snell's window) is air and takes none of it. A
 * pixel nothing was drawn to is water to the end of sight: the in-scattered colour alone, which
 * is what hides an unloaded horizon. A host that runs this pass turns its own underwater fog off. */

typedef struct cx_underwater_settings {
    float extinction[3];     /* light lost per block of water crossed, per channel */
    float scatter_color[3];  /* what a deep, level look just under the surface scatters back (working space) */
    float depth_falloff;     /* how fast daylight dies with depth below the surface, per block */
    float min_light;         /* the share of daylight no depth takes away, 0 .. 1 */
    float caustics_strength; /* light focused on the bed, relative to the bed's own (0 = none) */
    float caustics_scale;    /* caustic cells per block */
    float caustics_depth;    /* depth below the surface (blocks) by which caustics have faded out */
    float shaft_strength;    /* sun shafts, relative to the sun's colour (0 = none) */
    int32_t shaft_steps;     /* march steps, 0 .. 32 (0 = none) */
    float shaft_distance;    /* how far along the ray shafts are marched, blocks */
    float shaft_scale;       /* shaft cells per block at the surface */
    float distortion;        /* image wobble, in screen heights (0 = none) */
    float pattern_period;    /* the procedural patterns repeat every this many blocks (> 0) */
} cx_underwater_settings;

/* Clear sea water: extinction (0.14, 0.045, 0.028), a blue scatter colour, daylight halved every
 * ~12 blocks of depth down to a 6% floor, light caustics and shafts (12 steps over 40 blocks),
 * a faint wobble, period 4096. Returns CX_OK or CX_ERR_ARG (null). No GL. */
int32_t cx_underwater_settings_default(cx_underwater_settings* out);

/* What `distance` blocks of water do along a ray from an eye `eye_depth` blocks under the
 * surface, looking along a unit direction whose up component is `dir_y`: the share of the light
 * behind that arrives (out_transmit, per channel) and the light the water adds, as a multiple of
 * scatter_color lit at the surface (out_inscatter, per channel). The path stops at the surface.
 * The closed form the fragment stage evaluates, for hosts (a matching mirror colour, gameplay
 * visibility) and tests. Returns CX_OK or CX_ERR_ARG. No GL. */
int32_t cx_underwater_fog(const cx_underwater_settings* settings, float eye_depth, float dir_y, float distance,
                          float out_transmit[3], float out_inscatter[3]);

/* One frame's view. Matrices are column-major (OpenGL). */
typedef struct cx_underwater_frame {
    int64_t origin[3];        /* the render origin, blocks */
    float projection[16];
    float view[16];           /* render space -> eye space */
    float camera[3];          /* the eye, render space */
    float surface_y;          /* the water surface above the eye, render space */
    float time;               /* seconds */
    float sun_direction[3];   /* toward the key light, unit */
    float sun_color[3];       /* its colour x strength */
    float ambient;            /* ambient light level, 0 .. 1 */
    int32_t scene_depth_unit; /* texture units the scene copies are bound on during the draw */
    int32_t scene_color_unit;
} cx_underwater_frame;

typedef struct cx_underwater cx_underwater;

/* Compiles the pass: `vert` a fullscreen triangle at attribute 0 writing vUv, `frag` the
 * engine's /shaders/water/underwater.frag. Starts with the default settings. Needs GL. */
cx_underwater* cx_underwater_create(const char* vert, const char* frag);

/* Replaces the settings (copied). Returns CX_OK or CX_ERR_ARG (null, shaft_steps out of range,
 * pattern_period <= 0, min_light outside 0 .. 1, a negative extinction, a non-finite value). */
int32_t cx_underwater_set_settings(cx_underwater* u, const cx_underwater_settings* settings);

/* Copies the current settings into `out`. Returns CX_OK or CX_ERR_ARG. No GL. */
int32_t cx_underwater_get_settings(const cx_underwater* u, cx_underwater_settings* out);

/* Copies the bound draw framebuffer's colour and depth (its viewport rectangle) and redraws the
 * colour through the pass. Depth is not written. Restores the GL state it changes (program,
 * vertex array, the two texture units and the active unit, depth test, depth mask, blending,
 * culling). Returns CX_OK, CX_ERR_ARG (null, bad units, a singular projection) or CX_ERR_GL. */
int32_t cx_underwater_draw(cx_underwater* u, const cx_underwater_frame* frame);

/* ABI 7. The host's copies of the scene, as cx_water_set_scene: used by the draws that follow. */
int32_t cx_underwater_set_scene(cx_underwater* u, uint32_t depth, uint32_t color);

/* Deletes the program, the triangle and the scene copies. Needs the context current. NULL is
 * ignored. */
void cx_underwater_destroy(cx_underwater* u);

/* ABI 3. cx_underwater_draw through a program the HOST linked: the engine's fullscreen vertex
 * stage and /shaders/water/underwater.frag with the host's hooks spliced in (how much of the key
 * light reaches a point in the water: shadow maps, cloud shadows), whose own uniforms the host
 * has set on it. The pass sets its uniforms on that program by name. `program` 0 is the pass's
 * own (no hooks). Same state contract and return codes as cx_underwater_draw. */
int32_t cx_underwater_draw_with(cx_underwater* u, uint32_t program, const cx_underwater_frame* frame);

/* ---------------------------------------------------------------------------------------------
 * Volumetrics: a ray-marched participating medium lit from a light volume (OpenMason #112)
 * ------------------------------------------------------------------------------------------- */

/* One pass draws one medium that fills a level slab of the world: clouds, a fog bank, smoke.
 * What the medium IS belongs to the host: a GLSL module (the contract is in the engine's
 * /shaders/volume/volume_common.glsl) says how dense it is at a point and how a lit sample looks.
 * The pass supplies everything that is expensive and the same for any medium:
 *
 *   - a LIGHT VOLUME: for every point of the slab, the optical depth toward up to two lights and
 *     toward the sky, in 3D textures around the eye (a fine cascade near, a coarse one out to the
 *     fade distance). It is baked by propagation, layer by layer away from each light, a few
 *     layers a frame, so the march reads one texel per sample where it would march toward the
 *     light, and a shadow reaches as far as the slab does. Any shader can sample it
 *     (cx_volume_light_bind): the medium's shadow on the ground, light shafts, fog.
 *   - the MARCH at reduced resolution, dithered per pixel and frame, with distance-grown steps,
 *     clear-air striding and quality levels by distance;
 *   - TEMPORAL accumulation into a reprojected history, camera-relative (a render-origin rebase
 *     changes nothing), which also lets the march visit only a quarter of the pixels a frame;
 *   - a depth-aware COMPOSITE over the bound draw framebuffer, blend (ONE, SRC_ALPHA);
 *   - the buffers a host sorts translucent surfaces against (cx_volume_textures).
 *
 * cx_volume_render is the one call a frame. It restores every piece of GL state it changes:
 * program, vertex array, both framebuffer bindings, viewport, the texture AND sampler-object
 * bindings of the units it was given, the active unit, depth test and mask, blending and its
 * functions, culling, the scissor test. */

#define CX_VOLUME_MAX_CASCADES 2
#define CX_VOLUME_MAX_LIGHTS 2
#define CX_VOLUME_MAX_VARIANTS 4

/* The GLSL the pass is built from. The four stage sources are the engine's
 * (/shaders/volume/volume_march.frag, volume_light_bake.frag, volume_temporal.frag,
 * volume_composite.frag) with their #include lines resolved; the pass splices the host's text
 * into them at their marker lines:
 *   "// @volume-module"   <- module          (march and light bake)
 *   "// @volume-entry"    <- entry_module    (temporal and composite)
 *   "// @volume-defines"  <- a variant's defines (march), light_defines (light bake)
 * A march program is linked per variant (a medium that is cheaper to draw without one of its
 * features compiles it out: `#define NO_DECK`), and the frame picks one. */
typedef struct cx_volume_sources {
    const char* fullscreen_vert; /* a fullscreen triangle at attribute 0 writing vUv */
    const char* march_frag;
    const char* light_frag;
    const char* temporal_frag;
    const char* composite_frag;
    const char* module;          /* the medium, includes resolved */
    const char* entry_module;    /* its volEntry alone, includes resolved */
    int32_t variant_count;       /* 1 .. CX_VOLUME_MAX_VARIANTS */
    const char* variant_defines[CX_VOLUME_MAX_VARIANTS]; /* GLSL lines, or NULL for none */
    const char* light_defines;   /* GLSL lines for the light bake, or NULL */
} cx_volume_sources;

typedef struct cx_volume_settings {
    /* The light volume. */
    int32_t cascade_count;                           /* 1 .. CX_VOLUME_MAX_CASCADES; cascade 0 is the finest */
    int32_t light_texels[CX_VOLUME_MAX_CASCADES];    /* texels per side, 16 .. 512 */
    int32_t light_layers[CX_VOLUME_MAX_CASCADES];    /* level layers, bottom to top of the slab, 4 .. 128 */
    float light_texel[CX_VOLUME_MAX_CASCADES];       /* blocks per texel (> 0, each cascade coarser than the last) */
    float light_reach;       /* blocks after which a shadow has faded to 1/e of its depth; 0 = never */
    float sky_reach;         /* the same for what hides the sky overhead (> 0) */
    float min_light_slope;   /* the least a light's direction climbs or sinks, as a sine, (0, 1]: a
                              * ray along a level slab would cross the same medium for ever */
    int32_t bake_budget;     /* texel samples the bake may take per frame, >= 1 (a layer costs
                              * texels^2 x the samples its slope needs; at least a layer in turn) */
    int32_t max_bake_steps;  /* most samples along one layer-to-layer segment, 1 .. 16 */
    /* The march. */
    int32_t divisor;         /* the buffer's resolution: 1 / divisor of the viewport per axis, 1 .. 4 */
    int32_t interleave;      /* 1: every buffer pixel is marched every frame. 2: one pixel of each 2x2
                              * block a frame, in rotation; the other three keep their reprojected
                              * history (a quarter of the march, the same picture once it settles) */
    int32_t max_steps;       /* per ray, 8 .. 512 */
    float min_step;          /* blocks: the step at the eye ... */
    float max_step;          /* ... and far away */
    float step_growth;       /* step length per block of distance, between them */
    float empty_stride;      /* how much longer a step through clear air is, >= 1 */
    float max_step_depth;    /* most optical depth one step crosses inside the medium */
    float min_transmittance; /* a ray this opaque ends */
    float low_stride;        /* how much longer a step is at the lowest quality, >= 1 */
    float local_light_step;  /* reach (blocks) of the one extra sample toward light 0 at full
                              * quality, which keeps the fine self-shadowing; 0 = none */
    float cheap_light_below; /* transmittance below which that sample takes the broad shape only */
    float local_sky_step;    /* blocks of the column overhead the march reads itself (two samples at
                              * full quality, one at medium) in place of the volume's sky channel,
                              * which keeps the fine sky occlusion (creases in a shaded underside);
                              * 0 = none */
    int32_t local_quality;   /* the lowest quality that still takes the extra samples: 0 = full
                              * only, 1 = medium too, 2 = all */
    float lod_footprint;     /* a pixel wider than this (blocks) is at least medium quality */
    float lod_dither;        /* share the quality boundaries are dithered by, 0 .. 1 */
    /* Temporal and composite. */
    float history_weight;    /* share of each frame that is history, 0 .. 0.98 */
    float far_distance;      /* blocks a ray with no medium is reprojected at */
    float depth_tolerance;   /* relative depth difference at which the upsample's weight is 1/e */
    float composite_dither;  /* triangular noise on the composite, in 8-bit steps (0 = none) */
} cx_volume_settings;

/* Two cascades of 256^2 x 32 texels (8 and 48 blocks a texel), shadows that fade over 400
 * blocks and sky over 12, slopes of at least 0.05, 300,000 samples a frame; a half-resolution
 * march of up to 256 steps from 2 to 40 blocks growing 0.01 a block, clear-air stride 2, 0.35
 * optical depth a step, every pixel every frame, rays ending at 1% transmittance, low-quality stride 1.5, a 3-block
 * local light sample and 15 blocks of local sky down to medium quality; nine tenths history. Returns CX_OK or CX_ERR_ARG (null). No GL. */
int32_t cx_volume_settings_default(cx_volume_settings* out);

enum {
    CX_VOLUME_LIGHT = 1,          /* bake this frame's share of the light volume */
    CX_VOLUME_DRAW = 2,           /* march, accumulate and composite into the bound draw framebuffer */
    CX_VOLUME_RESET_HISTORY = 4,  /* a camera cut: do not read last frame's history */
    CX_VOLUME_REBUILD_LIGHT = 8   /* the medium or its light changed at a stroke: bake every layer now */
};

/* One frame. Matrices are column-major (OpenGL). A host that needs the light volume before it
 * draws the medium (to shade the ground with it) calls cx_volume_render twice: CX_VOLUME_LIGHT
 * early, CX_VOLUME_DRAW later. */
typedef struct cx_volume_frame {
    int64_t origin[3];        /* the render origin, blocks: render space = world - origin */
    float projection[16];
    float view[16];           /* render space -> eye space */
    float camera[3];          /* the eye, render space */
    float slab_bottom;        /* the medium's slab, render-space heights (bottom < top) */
    float slab_top;
    float fade_start;         /* the medium thins out from here, blocks over the ground ... */
    float fade_end;           /* ... and is gone here (> fade_start) */
    float lod_medium;         /* ray distance where medium quality begins ... */
    float lod_low;            /* ... and low quality */
    int32_t light_count;      /* 1 .. CX_VOLUME_MAX_LIGHTS */
    float light_direction[CX_VOLUME_MAX_LIGHTS][3]; /* toward each light, unit */
    int32_t variant;          /* which march program, 0 .. variant_count - 1 */
    int32_t flags;            /* CX_VOLUME_* */
    int32_t units_2d[5];      /* five different texture units for the pass's 2D textures ... */
    int32_t units_3d[2];      /* ... and two more for the light volume's cascades, all 0 .. 79 */
    float curve;              /* how fast the slab sinks away from the eye: the medium is drawn curve * d * d blocks
                               * lower where it is d blocks off over the ground, so a layer comes down to the horizon
                               * as over a round world. 0 = level; >= 0. What the medium is, its light volume and its
                               * shadows know nothing of it: they stay level. */
    float dissolve_start;     /* the scene's own surfaces dissolve into the sky behind them from here, blocks over the
                               * ground (the far distance of the host's fog) ... */
    float dissolve_end;       /* ... and are gone here; <= dissolve_start: they never do. The medium behind such a
                               * surface shows through it as the sky does, or far land would cut its outline into it. */
} cx_volume_frame;

typedef struct cx_volume cx_volume;

/* Splices and links the programs and creates the pass with the default settings. Its textures
 * are allocated on the first cx_volume_render. Needs GL. Returns NULL on failure (a missing
 * source or marker, variant_count out of range, a shader that fails to compile: the log is in
 * cx_last_error). */
cx_volume* cx_volume_create(const cx_volume_sources* sources);

/* Replaces the settings (copied); a changed light volume layout is reallocated and rebuilt on
 * the next render. Returns CX_OK or CX_ERR_ARG (null, or a value outside the ranges above). No GL. */
int32_t cx_volume_set_settings(cx_volume* v, const cx_volume_settings* settings);

/* Copies the current settings into `out`. Returns CX_OK or CX_ERR_ARG. No GL. */
int32_t cx_volume_get_settings(const cx_volume* v, cx_volume_settings* out);

/* The linked programs' GL names, for the host to set its modules' uniforms on (they keep their
 * values between frames): [0 .. variant_count - 1] the march variants, then the light bake, the
 * temporal stage and the composite (the last two run the entry module). `capacity` is the
 * length of `out`; returns the number written (variant_count + 3), or CX_ERR_ARG. */
int32_t cx_volume_programs(const cx_volume* v, uint32_t* out, int32_t capacity);

/* Runs the stages the frame's flags ask for (see the section's head). Returns CX_OK, CX_ERR_ARG
 * (null, a slab or fade that is empty, light_count or variant out of range, a zero light
 * direction, units that repeat or leave 0 .. 79, a singular view-projection) or CX_ERR_GL. */
int32_t cx_volume_render(cx_volume* v, const cx_volume_frame* frame);

/* Readies the bound program `program` (it must be current) to sample the light volume through
 * /shaders/volume/volume_light.glsl: sets that file's uniforms as of the last render, for render-space
 * coordinates measured from `origin` (as cx_volume_frame's: the origin of the frame being drawn NOW,
 * which may have stepped since that render; ABI 8), and binds
 * the cascades on texture units first_unit and first_unit + 1, where they stay (the active unit
 * is restored). Before the first bake the program is told there is no volume (everything
 * unshadowed). Uniforms the program lacks are skipped. Returns CX_OK, CX_ERR_ARG (null, program
 * 0, first_unit outside 0 .. 78) or CX_ERR_GL. */
int32_t cx_volume_light_bind(cx_volume* v, uint32_t program, int32_t first_unit, const int64_t origin[3]);

/* GL texture names (0 where not yet allocated): [0] the accumulated buffer drawn this frame
 * (rgb premultiplied light, a transmittance; 0 when CX_VOLUME_DRAW did not run this frame),
 * [1] each of its pixels' distance to the medium it shows in the red channel (RG16F; < 0 where
 * none), [2] and [3] the light volume's cascades (3D, RGBA16F). Returns CX_OK or CX_ERR_ARG. */
int32_t cx_volume_textures(const cx_volume* v, uint32_t out[4]);

/* ABI 7. The host's copy of the scene's depth, as cx_water_set_scene: used by the renders that
 * follow; 0 returns to the pass's own. Returns CX_OK or CX_ERR_ARG (null). No GL. */
int32_t cx_volume_set_scene(cx_volume* v, uint32_t depth);

/* Bytes of GPU memory the pass's textures hold now. 0 for NULL. No GL. */
int64_t cx_volume_gpu_bytes(const cx_volume* v);

/* Light-volume layers the last cx_volume_render baked (for the host's profiler and tests). */
int32_t cx_volume_last_bake(const cx_volume* v);

/* Turns the pass's own GPU timing on (non-zero) or off: with it on, cx_volume_render brackets
 * its stages with timestamp queries, read back a few frames later so nothing stalls. Off by
 * default. Returns CX_OK or CX_ERR_ARG (null). No GL. */
int32_t cx_volume_profile(cx_volume* v, int32_t enable);

/* The newest stage times that have come back, milliseconds of GPU time: [0] the light bake,
 * [1] the depth copy and the march, [2] the temporal stage, [3] the composite. Zeros until a
 * profiled frame has come back. Returns CX_OK or CX_ERR_ARG. No GL. */
int32_t cx_volume_timings(const cx_volume* v, float out_ms[4]);

/* Deletes the programs, textures and framebuffers. Needs the context current. NULL is ignored. */
void cx_volume_destroy(cx_volume* v);

/* ---------------------------------------------------------------------------------------------
 * Post stack (OpenMason #127): bloom, tone curve + grading, ambient occlusion, anti-aliasing
 * ------------------------------------------------------------------------------------------- */

/* The final pass of cx_tonemap grown into the frame's whole post stack. Every effect is off in
 * cx_post_defaults, and then cx_post_finish draws exactly what cx_tonemap_draw draws (same
 * shader, same uniforms), so a host opts into each effect on its own.
 *
 * A frame, in the host's order:
 *
 *     cx_post_begin_frame(post, scene_fbo)            after the host cleared its scene target
 *     cx_post_ambient_capture(post, scene_fbo, 1)     around the opaque draws that write their
 *     ... opaque draws ...                            ambient light to location 1
 *     cx_post_ambient_capture(post, scene_fbo, 0)
 *     cx_post_ambient_occlusion(post, &ao_frame)      before anything that reads the scene back
 *     ... the rest of the scene ...                   (water, translucents, particles)
 *     cx_post_finish(post, &frame)                    into the display framebuffer
 *
 * The scene is the host's HDR colour (cx_tonemap's working space: display-referred gamma 2.2,
 * unclamped). Bloom and the tone curve work on it decoded to linear light and exposed.
 *
 * AMBIENT OCCLUSION takes away only ambient light, which a post pass cannot tell from the rest,
 * so the host captures it: cx_post_ambient_attach gives the host's scene framebuffer a second
 * colour attachment (RGBA16F), and while capture is on, opaque shaders write to location 1
 * (engine GLSL /shaders/postfx/ambient_out.glsl, masonWriteAmbient):
 *     rgb = the part of the colour written to location 0 that ambient light contributed, as it
 *           reaches the screen (after the host's fog), in the scene's working space;
 *     a   = the fragment's view depth (1 / gl_FragCoord.w).
 * The pass computes occlusion from the scene depth (normals rebuilt from it), half resolution,
 * blurred depth-aware, and subtracts rgb * (1 - occlusion) from the scene colour where the tag
 * still matches the depth buffer: a pixel a later draw covered without writing location 1 keeps
 * its colour. Where capture is off, location 1 is not a draw buffer and those writes vanish.
 *
 * Threading, GL state and errors as the rest of this header. */

enum {
    CX_TONEMAPPER_ACES = 0, /* Narkowicz's fitted ACES (cx_tonemap's curve) */
    CX_TONEMAPPER_AGX = 1   /* Sobotka's AgX, its contrast curve fitted as a sigmoid */
};

enum {
    CX_AA_NONE = 0,
    CX_AA_FXAA = 1, /* Lottes' FXAA 3.11 quality, on the display image */
    CX_AA_SMAA = 2, /* SMAA 1x (Jimenez et al. 2012): luma edges, the area / search textures'
                     * blending weights, then neighbourhood blending, on the display image */
    CX_AA_TAA = 3   /* temporal: the host jitters its projection by cx_post_jitter each frame;
                     * the HDR scene is blended with its reprojected history (clipped to the
                     * current neighbourhood) before bloom and the tone curve */
};

/* The post stack's values: data the host owns. Every field is 4 bytes (Java mirrors it as
 * consecutive int/float slots). Out-of-range values are clamped by cx_post_set_settings. */
typedef struct cx_post_settings {
    /* ---- tone curve + grading ---- */
    int32_t tonemapper;      /* CX_TONEMAPPER_*. Default ACES. */
    int32_t grade;           /* non-zero: apply the grade below (display space, after the curve).
                              * 0 (default): skipped entirely. */
    float lift[3];           /* raises the darks: c + lift * (1 - c). Default 0. [-1, 1] */
    float gamma[3];          /* bends the mids: c ^ (1 / gamma). Default 1. [0.05, 8] */
    float gain[3];           /* scales the brights: c * gain. Default 1. [0, 8] */
    float saturation;        /* about Rec.709 luma. Default 1. [0, 4] */
    float lut_strength;      /* mix toward the 3D LUT (cx_post_set_lut); no LUT = no effect.
                              * Default 1. [0, 1] */
    /* ---- bloom ---- */
    int32_t bloom;           /* non-zero: on. Default 0. */
    int32_t bloom_quality;   /* 0 low (4 levels, box filters), 1 medium (5, 13-tap down + tent up),
                              * 2 high (6). Default 1. */
    float bloom_threshold;   /* exposed linear luminance where the glow begins. Default 1. [0, 64] */
    float bloom_knee;        /* soft knee as a fraction of the threshold. Default 0.5. [0, 1] */
    float bloom_intensity;   /* how much of the glow is added. Default 0.05. [0, 4] */
    float bloom_radius;      /* the upsample tent's reach, 0..1 of a texel per level. Default 0.85. */
    float bloom_clamp;       /* brightest exposed linear value a pixel feeds the glow (fireflies).
                              * Default 32. [threshold, 65504] */
    /* ---- ambient occlusion ---- */
    int32_t ao;              /* non-zero: on. Default 0. */
    int32_t ao_quality;      /* 0 low (4 directions x 3 steps), 1 medium (6 x 4), 2 high (8 x 6).
                              * Default 1. */
    float ao_radius;         /* world units the occluder search reaches. Default 1. [0.05, 16] */
    float ao_strength;       /* how much of the ambient light full occlusion takes. Default 0.8.
                              * [0, 1] */
    float ao_power;          /* contrast: occlusion ^ power. Default 1.5. [0.25, 8] */
    float ao_bias;           /* the angle (as a cosine) a horizon must rise above the surface to
                              * count, against self-occlusion on flat ground. Default 0.1. [0, 0.5] */
    float ao_fade_start;     /* view distance where AO begins to fade out. Default 48. */
    float ao_fade_end;       /* view distance where it is gone. Default 96. (>= fade_start) */
    float ao_tag_tolerance;  /* relative view-depth difference at which an ambient tag no longer
                              * belongs to the pixel. Default 0.02. [0.001, 0.5] */
    /* ---- anti-aliasing ---- */
    int32_t aa;              /* CX_AA_*. Default NONE. */
    int32_t aa_quality;      /* FXAA: 0 low (5 search steps), 1 medium (8), 2 high (12). SMAA: the
                              * LOW / MEDIUM / HIGH presets. TAA: 0 bilinear history, 1 and 2
                              * Catmull-Rom history (sharper). Default 1. */
    float fxaa_subpixel;     /* sub-pixel aliasing removal. Default 0.75. [0, 1] */
    float taa_feedback;      /* TAA: how much of the history a still pixel keeps each frame (the
                              * rest is the new frame). Default 0.9. [0, 0.98] */
    float taa_near;          /* TAA: view distance below which a pixel is screen-locked: a first-
                              * person layer drawn over the world moves with the camera, so its
                              * history is read where it was on screen instead of reprojected as
                              * world (which would smear it), and the world's pixels never take its
                              * depth. Default 0 (none). [0, 64] */
} cx_post_settings;

/* The engine's defaults: every effect off, values as documented above. Returns CX_OK or
 * CX_ERR_ARG (null). No GL. */
int32_t cx_post_defaults(cx_post_settings* out);

/* The GLSL the stack links, with #include lines resolved (engine resources postfx/). */
typedef struct cx_post_sources {
    const char* vertex;     /* fullscreen.vert: attribute 0, writes vUv */
    const char* tonemap;    /* tonemap.frag (cx_tonemap's, with the stack's uniforms) */
    const char* bloom_down; /* bloom_down.frag */
    const char* bloom_up;   /* bloom_up.frag */
    const char* ao;         /* ao.frag */
    const char* ao_blur;    /* ao_blur.frag */
    const char* ao_apply;   /* ao_apply.frag */
    const char* fxaa;       /* fxaa.frag */
    const char* smaa_edge_vert;    /* smaa_edge.vert   (each includes postfx/smaa/SMAA.hlsl) */
    const char* smaa_edge_frag;    /* smaa_edge.frag */
    const char* smaa_weight_vert;  /* smaa_weight.vert */
    const char* smaa_weight_frag;  /* smaa_weight.frag */
    const char* smaa_blend_vert;   /* smaa_blend.vert */
    const char* smaa_blend_frag;   /* smaa_blend.frag */
    const char* taa;               /* taa.frag (with the vertex stage above) */
} cx_post_sources;

typedef struct cx_post cx_post;

/* Links every program (the SMAA programs per quality on first use) and uploads SMAA's area and
 * search textures. Needs GL. NULL (cx_last_error says which stage) on failure. */
cx_post* cx_post_create(const cx_post_sources* sources);

/* Replaces / reads the settings (clamped on the way in). Returns CX_OK or CX_ERR_ARG. No GL. */
int32_t cx_post_set_settings(cx_post* p, const cx_post_settings* settings);
int32_t cx_post_get_settings(const cx_post* p, cx_post_settings* out);

/* The grading LUT: `size`^3 RGBA8 texels, red fastest, then green, then blue (a 3D texture's
 * order), indexed by the display colour after lift/gamma/gain and saturation. size 2..64;
 * NULL or size 0 removes it. Returns CX_OK, CX_ERR_ARG or CX_ERR_GL. */
int32_t cx_post_set_lut(cx_post* p, const uint8_t* rgba, int32_t size);

/* Gives framebuffer `fbo` (the host's scene target, `width` x `height`) the ambient capture
 * attachment at COLOR_ATTACHMENT1, (re)allocating it when the size changed. Call after creating
 * or resizing the target (always: a recreated framebuffer may reuse the old name). While AO is
 * off and nothing was ever allocated it only records the framebuffer; the attachment is made
 * when AO turns on (cx_post_begin_frame). Draw buffers stay {COLOR_ATTACHMENT0} until capture is turned on.
 * Restores the framebuffer bindings. Returns CX_OK, CX_ERR_ARG or CX_ERR_GL. */
int32_t cx_post_ambient_attach(cx_post* p, uint32_t fbo, int32_t width, int32_t height);

/* Starts a frame: clears the capture attachment (nothing captured yet) when AO is on. A no-op
 * without an attachment or with AO off. Restores the framebuffer bindings and the clear state.
 * Returns CX_OK, CX_ERR_ARG or CX_ERR_GL. */
int32_t cx_post_begin_frame(cx_post* p, uint32_t fbo);

/* Turns capture on (draw buffers {COLOR_ATTACHMENT0, COLOR_ATTACHMENT1}) or off ({COLOR_
 * ATTACHMENT0, NONE}) for `fbo`. With AO off or no attachment it only ever sets the off state.
 * Restores the framebuffer bindings. Returns CX_OK, CX_ERR_ARG or CX_ERR_GL. */
int32_t cx_post_ambient_capture(cx_post* p, uint32_t fbo, int32_t on);

typedef struct cx_post_ao_frame {
    uint32_t scene_color;  /* the scene's colour texture (the pass draws into it) */
    uint32_t scene_depth;  /* the scene's depth texture (sampled, never written) */
    int32_t width;         /* the scene's size */
    int32_t height;
    float projection[16];  /* column-major perspective projection the scene was drawn with */
    uint32_t frame_index;  /* changes the noise pattern each frame (0 = fixed) */
} cx_post_ao_frame;

/* Occludes the captured ambient light (see the section head). A no-op with AO off or nothing
 * attached. Restores every GL state it touches. Returns CX_OK, CX_ERR_ARG or CX_ERR_GL. */
int32_t cx_post_ambient_occlusion(cx_post* p, const cx_post_ao_frame* frame);

/* TAA's sub-pixel offset for the frame about to be drawn at `width` x `height`, in NDC: the host
 * draws the scene with  projection' = translate(out[0], out[1], 0) x projection  (for a
 * perspective projection: P[8] -= out[0], P[9] -= out[1]). A Halton (2, 3) sequence of 8, one
 * step per cx_post_finish. (0, 0) while TAA is off. Returns CX_OK or CX_ERR_ARG. No GL. */
int32_t cx_post_jitter(const cx_post* p, int32_t width, int32_t height, float out[2]);

typedef struct cx_post_frame {
    uint32_t scene_color;    /* the HDR scene colour texture */
    int32_t width;           /* its size */
    int32_t height;
    float exposure;          /* as cx_tonemap_draw */
    float night_adaptation;  /* as cx_tonemap_draw */
    /* ---- TAA (read only with CX_AA_TAA) ---- */
    uint32_t scene_depth;    /* the scene's depth texture; 0 = no history this frame */
    float reprojection[16];  /* column-major: the UNjittered current NDC (x, y, depth, 1) to the
                              * previous frame's clip space (previous view-projection x inverse of
                              * the current one, both unjittered, in one render space) */
    float projection[16];    /* column-major, the UNjittered projection (view depth for taa_near) */
    int32_t reset;           /* non-zero: drop the history (a cut, a teleport, a new world) */
} cx_post_frame;

/* TAA (resolving the scene with its history), bloom, the tone curve, the grade and the
 * display-space anti-aliasing, into the draw framebuffer bound at the call with its current
 * viewport. Advances cx_post_jitter's sequence. Leaves what cx_tonemap_draw leaves (depth test, depth writes
 * and blending off, unit 0 active, no program, no vertex array), units 0 .. 2 with no 2D texture
 * bound, and the host's framebuffers and viewport bound again. Returns CX_OK, CX_ERR_ARG or CX_ERR_GL. */
int32_t cx_post_finish(cx_post* p, const cx_post_frame* frame);

enum {
    CX_POST_TEXTURE_AMBIENT = 0, /* the capture attachment (RGBA16F) */
    CX_POST_TEXTURE_AO = 1,      /* the blurred half-resolution occlusion (r) + view depth (g) */
    CX_POST_TEXTURE_BLOOM = 2,   /* the glow at half resolution (exposed linear light) */
    CX_POST_TEXTURE_TAA = 3,     /* the last TAA resolve (the history, HDR working space) */
    CX_POST_TEXTURE_SMAA_EDGES = 4,  /* SMAA's edges (rg) */
    CX_POST_TEXTURE_SMAA_WEIGHTS = 5 /* SMAA's blending weights (rgba) */
};

/* A GL texture name for debug views and tests (0 when not allocated). */
uint32_t cx_post_texture(const cx_post* p, int32_t which);

/* Deletes the programs, textures and framebuffers (and detaches nothing: the host deletes its
 * own framebuffer). Needs the context current. NULL is ignored. */
void cx_post_destroy(cx_post* p);

/* ---------------------------------------------------------------------------------------------
 * God rays: screen-space sun shafts (ported from the Java GodRaysEffect, OpenMason #127)
 * ------------------------------------------------------------------------------------------- */

/* GPU Gems 3 ch. 13: a half-resolution mask of the sun's glow where the scene depth is the far
 * plane (the sky leaves depth 1), scaled by how much sky light reaches the eye (the host's
 * transmittance texture, alpha), then a 64-sample radial blur toward the sun's screen position,
 * ADDED into the bound draw framebuffer (the HDR scene, before the tone map). Fades out as the
 * sun nears the screen edge; nothing is drawn with the sun behind the camera. Operation for
 * operation the Java pass it replaced (JOML's fused vector x matrix included). */

typedef struct cx_godrays cx_godrays;

/* `vert` fullscreen.vert, `occlusion` godrays_occlusion.frag, `blur` godrays_blur.frag. Needs GL. */
cx_godrays* cx_godrays_create(const char* vert, const char* occlusion, const char* blur);

typedef struct cx_godrays_frame {
    uint32_t scene_depth;        /* the scene's depth texture (0: nothing is drawn) */
    uint32_t sky_transmittance;  /* alpha = sky light reaching the eye; 0 = none (all of it) */
    int32_t width;               /* the output's size */
    int32_t height;
    float view[16];              /* column-major camera view matrix */
    float projection[16];        /* column-major projection */
    float sun_direction[3];      /* toward the sun, world space, normalised */
    float sun_color[3];          /* sunlight's colour, brightest channel 1 */
    float strength;              /* 0..1 (<= 0.001: nothing is drawn) */
} cx_godrays_frame;

/* Draws the shafts into the draw framebuffer bound at the call (viewport set to width x height).
 * Restores every GL state it touches except the viewport, which it leaves at the output's size.
 * Returns CX_OK, CX_ERR_ARG or CX_ERR_GL. */
int32_t cx_godrays_apply(cx_godrays* g, const cx_godrays_frame* frame);

/* 1 when the last cx_godrays_apply drew, 0 when it skipped (sun behind, off screen, no strength). */
int32_t cx_godrays_drew(const cx_godrays* g);

/* Deletes the programs and the mask target. Needs the context current. NULL is ignored. */
void cx_godrays_destroy(cx_godrays* g);

#ifdef __cplusplus
}
#endif
