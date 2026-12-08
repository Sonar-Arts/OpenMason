/* Cenda render (cx_*): the engine's native OpenGL passes, consumed by Java via FFM
 * (com.openmason.engine.rendering.CendaRender). The first GL code in Cenda: the physically
 * based sky's look-up tables (Hillaire, EGSR 2020) and the final tone-map pass, moved here
 * from Java under the Java feature freeze (OpenMason 21a677e2 had added them in Java).
 * ABI 2 adds the water passes (OpenMason #124): cx_water_*, a single-layer water surface that
 * refracts and reflects the scene behind it, and cx_underwater_*, the water volume seen from
 * inside.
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

#define CX_ABI_VERSION 3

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
 * offset). The depth buffer keeps the nearest water surface, so what draws next is occluded by
 * water in front of it. Returns CX_OK, CX_ERR_ARG (null, no pass begun) or CX_ERR_GL. */
int32_t cx_water_end(cx_water* w);

/* The pass's scene copies' GL texture names: [0] depth, [1] colour (0 before the first begin).
 * Returns CX_OK or CX_ERR_ARG. */
int32_t cx_water_textures(const cx_water* w, uint32_t out[2]);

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

/* Deletes the program, the triangle and the scene copies. Needs the context current. NULL is
 * ignored. */
void cx_underwater_destroy(cx_underwater* u);

/* ABI 3. cx_underwater_draw through a program the HOST linked: the engine's fullscreen vertex
 * stage and /shaders/water/underwater.frag with the host's hooks spliced in (how much of the key
 * light reaches a point in the water: shadow maps, cloud shadows), whose own uniforms the host
 * has set on it. The pass sets its uniforms on that program by name. `program` 0 is the pass's
 * own (no hooks). Same state contract and return codes as cx_underwater_draw. */
int32_t cx_underwater_draw_with(cx_underwater* u, uint32_t program, const cx_underwater_frame* frame);

#ifdef __cplusplus
}
#endif
