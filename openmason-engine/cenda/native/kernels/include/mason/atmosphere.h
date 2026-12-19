/* Mason atmosphere (matm_*): the engine's day/night and celestial cycle model and its fog model
 * (OpenMason #125), consumed by Java via FFM (com.openmason.engine.atmosphere.MasonAtmosphere).
 *
 * Two halves:
 *
 *  1. CELESTIAL. A world clock in ticks, the sun's and the moon's place in the sky from it
 *     (latitude, season, a slowed twilight, the moon's month and phases), and curves keyed by the
 *     sun's elevation that turn it into light (ambient level, sky colours). Everything a game
 *     tunes is data it passes in: the engine holds no day length, no palette. No GL: a server
 *     runs it.
 *
 *  2. FOG. One model for everything that lies between the eye and a surface, evaluated in closed
 *     form (no march): height fog in up to two exponential layers, a uniform medium around the
 *     eye (rain, snow, dust: the host's weather sets its density), and the far dissolve of the
 *     world into the sky. The air's light is the sky's own: the colour of the horizon in the
 *     direction looked along, with the evening's gold on the sun's side, the Earth's shadow
 *     opposite it and the sun's aureole, so fog and sky never part at the skyline. The frame's
 *     values live in ONE std140 uniform block (`MasonFog`, engine GLSL /shaders/atmosphere/fog.glsl),
 *     uploaded once a frame and shared by every program that includes the file: terrain, water,
 *     models, particles.
 *
 * Contract notes:
 *  - Lives in libcenda_kernels with its OWN handshake (matm_abi_version).
 *  - GL: only matm_fog_create / update / attach / destroy touch GL, through the table cx_gl_load
 *    resolved (cenda/render.h); they fail with MATM_ERR_GL until it has. Everything else runs
 *    without a context.
 *  - Threading: the pure functions are reentrant. A matm_clock has ONE writer at a time (advance,
 *    set, nudge); matm_clock_total may be called from any thread while it is written. A matm_fog
 *    belongs to the thread whose GL context is current. matm_last_error is per thread.
 *  - Frame of reference: +Y up, east -X, west +X, south +Z, north -Z. The sun rises in the east.
 *  - Errors: functions returning an integer return MATM_OK or a negative MATM_ERR_* code, and
 *    matm_last_error then describes the failure. Out-parameters are untouched on failure.
 */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MATM_ABI_VERSION 1

enum {
    MATM_OK = 0,
    MATM_ERR_ARG = -1,   /* null pointer, a value outside its documented range, a non-finite value */
    MATM_ERR_RANGE = -2, /* a clock that would leave 0 .. the last tick of max_day */
    MATM_ERR_GL = -3,    /* GL not loaded, or a GL object failed */
    MATM_ERR_ALLOC = -4  /* out of memory */
};

/* MATM_ABI_VERSION of the loaded library. */
int32_t matm_abi_version(void);

/* Text of the last failure on THIS thread ("" if none). Valid until the next matm_ call on this
 * thread. */
const char* matm_last_error(void);

/* ---------------------------------------------------------------------------------------------
 * Celestial cycle: the clock's units and the sky's geometry
 * ------------------------------------------------------------------------------------------- */

/* A world's day and sky. Time is counted in ticks; an absolute time is day * ticks_per_day + tick,
 * and tick 0 of every day is the moment the equinox sun rises due east.
 *
 * The sun: seen from latitude phi with declination delta, at hour angle h (0 on the meridian) it
 * stands at cos(delta) * (sin h, cos(phi) cos h, sin(phi) cos h) + sin(delta) * pole, the pole
 * being (0, sin(phi), -cos(phi)): it rises in the east (-X), culminates toward the south (+Z) and
 * sets in the west (+X), and the whole sky turns about the pole. Declination 0 is the equinox
 * path; a host that wants seasons moves it through the year.
 *
 * Twilight: the day's progress p is warped by p - D sin(4 pi p) / (4 pi) before it becomes the
 * hour angle, which slows the sky to 1 - D of its mean rate at the horizon crossings and speeds it
 * to 1 + D at noon and midnight. Sunrise, noon, sunset and midnight stay on their ticks.
 *
 * The moon: the sun turned back about the pole by the elongation 2 pi * phase, so it lags the sun
 * and rises later each day; phase 0 is new, 0.5 full. */
typedef struct matm_celestial_settings {
    int64_t max_day;           /* the last valid day, >= 0: bounds every clock */
    int32_t ticks_per_day;     /* > 0 */
    float day_length_seconds;  /* real seconds a day takes at clock speed 1, > 0 */
    float latitude_deg;        /* where the sky is seen from, degrees north, inside (-90, 90) */
    float declination_deg;     /* the sun's declination, -90 .. 90; 0 = equinox */
    float twilight_dilation;   /* D above, 0 .. < 1; 0 = none */
    float max_speed;           /* the largest valid clock speed, > 0 */
    double moon_cycle_days;    /* days from one new moon to the next, > 0 */
    double moon_epoch_days;    /* a moment of new moon, in days since the clock's zero (may be fractional) */
} matm_celestial_settings;

/* A plain world: 24000 ticks a day, a day every 1440 s, latitude 45, the equinox path, no
 * twilight dilation, clock speeds up to 1000, the real moon's 29.530588 days with a new moon at
 * time zero, days up to one thousand million. Returns MATM_OK or MATM_ERR_ARG (null). */
int32_t matm_celestial_settings_default(matm_celestial_settings* out);

/* MATM_OK when every field is inside its range, else MATM_ERR_ARG naming the first that is not. */
int32_t matm_celestial_settings_check(const matm_celestial_settings* settings);

/* The sky at one moment. Directions are unit vectors toward the body. */
typedef struct matm_celestial_state {
    int64_t day;              /* whole days elapsed */
    int64_t tick;             /* 0 .. ticks_per_day - 1 */
    float day_progress;       /* tick / ticks_per_day */
    float sky_angle;          /* the hour angle of the sky, radians: 0 with the sun on the meridian */
    float sun_direction[3];
    float moon_direction[3];
    float pole[3];            /* the point the sky turns about */
    float sun_elevation_deg;  /* the sun's height above the horizon, degrees */
    float moon_phase;         /* 0 .. < 1: 0 new, 0.25 first quarter, 0.5 full */
    float moon_elongation;    /* the angle from sun to moon, radians, 0 .. < 2 pi */
    float moon_illuminated;   /* the share of the disc that is sunlit, 0 .. 1 */
    float moon_brightness;    /* its light relative to a full moon (1): the observed phase curve */
} matm_celestial_state;

/* The sky at absolute time `total_ticks`. Returns MATM_OK or MATM_ERR_ARG (null, bad settings,
 * total_ticks negative). */
int32_t matm_celestial_at(const matm_celestial_settings* settings, int64_t total_ticks,
                          matm_celestial_state* out);

/* The hour angle (radians) of the sky at `day_progress` through a day (any real; its fraction is
 * used): -pi/2 at sunrise, 0 at noon, pi/2 at sunset. NaN for null settings. */
float matm_celestial_sky_angle(const matm_celestial_settings* settings, float day_progress);

/* The direction to a body on the sun's path at `day_progress` through its own day (0 rising, 0.25
 * highest, 0.5 setting). Returns MATM_OK or MATM_ERR_ARG. */
int32_t matm_celestial_direction(const matm_celestial_settings* settings, float day_progress, float out[3]);

/* The celestial pole, (0, sin(phi), -cos(phi)). Returns MATM_OK or MATM_ERR_ARG. */
int32_t matm_celestial_pole(const matm_celestial_settings* settings, float out[3]);

/* The moon's phase (0 .. < 1) on `day` at `tick` of it. NaN for null settings. */
float matm_moon_phase(const matm_celestial_settings* settings, int64_t day, int64_t tick);

/* 2 pi * phase. */
float matm_moon_elongation(float phase);

/* (1 - cos(elongation)) / 2. */
float matm_moon_illuminated(float phase);

/* The moon's light relative to a full moon, from the observed lunar phase curve (the regolith
 * back-scatters, so a quarter moon gives about a tenth of a full one, not a Lambertian half):
 * 10^(-0.4 m), m = 0.026 |a| + 4e-9 a^4, a the phase angle in degrees (0 at full). */
float matm_moon_brightness(float phase);

/* ---------------------------------------------------------------------------------------------
 * The clock
 * ------------------------------------------------------------------------------------------- */

/* A world clock: plain memory the host owns (zero-initialised or matm_clock_init). `total_ticks`
 * is read and written atomically, so any thread may read the time while one thread advances it;
 * the other fields belong to the writer. */
typedef struct matm_clock {
    int64_t total_ticks; /* day * ticks_per_day + tick */
    float sub_tick;      /* the fraction of a tick carried between advances, 0 .. < 1 */
    float speed;         /* 1 = one day every day_length_seconds */
    int32_t frozen;      /* non-zero: advance does nothing */
    int32_t reserved;    /* 0 */
} matm_clock;

/* The last valid absolute time: the final tick of max_day. 0 for null or bad settings. */
int64_t matm_clock_max_total(const matm_celestial_settings* settings);

/* Starts a clock at `total_ticks`, speed 1, running. Returns MATM_OK, MATM_ERR_ARG or
 * MATM_ERR_RANGE. */
int32_t matm_clock_init(matm_clock* clock, const matm_celestial_settings* settings, int64_t total_ticks);

/* The absolute time now (atomic load). 0 for null. */
int64_t matm_clock_total(const matm_clock* clock);

/* Advances by `delta_seconds` of real time at the clock's speed, carrying the fraction of a tick
 * to the next call (so steps shorter than a tick still add up). A frozen clock stays put.
 * Returns MATM_OK, MATM_ERR_ARG (null, delta negative or not finite) or MATM_ERR_RANGE (the step
 * would pass the last tick of max_day; the clock is unchanged). */
int32_t matm_clock_advance(matm_clock* clock, const matm_celestial_settings* settings, float delta_seconds);

/* Sets the absolute time and drops the carried fraction. Returns MATM_OK, MATM_ERR_ARG or
 * MATM_ERR_RANGE. */
int32_t matm_clock_set(matm_clock* clock, const matm_celestial_settings* settings, int64_t total_ticks);

/* Sets the time of day (`tick` wrapped into a day), staying on the current day. */
int32_t matm_clock_set_time_of_day(matm_clock* clock, const matm_celestial_settings* settings, int64_t tick);

/* Sets the speed. Returns MATM_OK or MATM_ERR_ARG (null, not finite, outside 0 .. max_speed). */
int32_t matm_clock_set_speed(matm_clock* clock, const matm_celestial_settings* settings, float speed);

/* Steers a following clock toward an authority's sample `authority_ticks` (a client toward its
 * server): an error in the time of day above `snap_ticks` snaps outright; a smaller one is
 * corrected by `converge_fraction` of itself (at least one tick), over the shorter way round the
 * day, so the sky never jumps. The day follows the authority's. Returns MATM_OK, MATM_ERR_ARG
 * (null, snap_ticks negative, converge_fraction outside (0, 1]) or MATM_ERR_RANGE
 * (authority_ticks outside the clock's range). */
int32_t matm_clock_nudge(matm_clock* clock, const matm_celestial_settings* settings, int64_t authority_ticks,
                         int64_t snap_ticks, float converge_fraction);

/* ---------------------------------------------------------------------------------------------
 * Curves: what the sun's height does to the light, as data
 * ------------------------------------------------------------------------------------------- */

#define MATM_TRACK_MAX_KEYS 12

enum {
    MATM_EASE_LINEAR = 0,     /* straight from the previous key */
    MATM_EASE_SMOOTH = 1,     /* smoothstep from the previous key */
    MATM_EASE_LINEAR_SINE = 2 /* linear in the SINE of x (x in degrees): for values that follow the
                               * height of a body, not its angle */
};

/* One key: at `x` the track has `value`; `ease` says how it is reached from the key before. */
typedef struct matm_track_key {
    float x;
    float value[3]; /* a colour, or a scalar in value[0] */
    int32_t ease;   /* MATM_EASE_*; ignored on the first key */
} matm_track_key;

/* A curve: keys in strictly increasing x. Before the first key it holds the first value, after
 * the last the last. x is whatever the host keys by; the sky model keys by the sun's elevation in
 * degrees. */
typedef struct matm_track {
    int32_t key_count; /* 1 .. MATM_TRACK_MAX_KEYS */
    matm_track_key keys[MATM_TRACK_MAX_KEYS];
} matm_track;

/* The track's value at `x`. Returns MATM_OK or MATM_ERR_ARG (null, key_count out of range, keys
 * not increasing, an unknown ease, a non-finite value). */
int32_t matm_track_eval(const matm_track* track, float x, float out[3]);

/* How the sky's light follows the sun and the moon: three tracks keyed by the sun's elevation
 * (degrees), whose FIRST key is the moonless night. Under moonlight that key's colour moves toward
 * the moonlit one, by `moon_light`. */
typedef struct matm_sky_settings {
    matm_track ambient;       /* ambient light level (value[0]) */
    matm_track zenith;        /* sky colour overhead */
    matm_track horizon;       /* sky colour at the horizon */
    float moonlit_zenith[3];  /* the night key of `zenith` under a full moon high in the sky */
    float moonlit_horizon[3]; /* ... and of `horizon` */
    float moon_rise_low;      /* moonlight fades in as the moon's direction climbs from this height ... */
    float moon_rise_high;     /* ... to this one (its y: the sine of its elevation); low < high */
} matm_sky_settings;

typedef struct matm_sky_state {
    float ambient;    /* the ambient track at the sun's elevation */
    float moon_light; /* the moon's brightness x how far it has risen, 0 .. 1 */
    float zenith[3];
    float horizon[3];
} matm_sky_state;

/* The sky's light for `celestial`. Returns MATM_OK or MATM_ERR_ARG (null, a bad track,
 * moon_rise_low >= moon_rise_high). */
int32_t matm_sky_at(const matm_sky_settings* settings, const matm_celestial_state* celestial,
                    matm_sky_state* out);

/* ---------------------------------------------------------------------------------------------
 * Fog
 * ------------------------------------------------------------------------------------------- */

#define MATM_FOG_LAYERS 2

/* One layer of height fog: densest at `base_height` and thinning exponentially above and below
 * it, so haze pools at a level (the sea, a valley floor) and neither the peaks nor the caves
 * under it fill up. Extinction at world height y:
 *   density * exp(-falloff_above * (y - base_height))   for y >= base_height
 *   density * exp(-falloff_below * (base_height - y))   for y <  base_height */
typedef struct matm_fog_layer {
    float density;       /* extinction per block at base_height, >= 0; 0 = no layer */
    float base_height;   /* world height */
    float falloff_above; /* per block, > 0 (1 / the scale height) */
    float falloff_below; /* per block, > 0 */
    float max_opacity;   /* the most the layer hides however long the ray, 0 .. 1 */
} matm_fog_layer;

/* The fog's look: data the host owns. */
typedef struct matm_fog_settings {
    matm_fog_layer layers[MATM_FOG_LAYERS];
    float haze_tint[3];   /* multiplies the sky light the layers scatter toward the eye (1 = the sky's own) */
    float start_distance; /* blocks from the eye before the layers begin, >= 0: nearer surfaces are
                           * untouched (and cost nothing) */
} matm_fog_settings;

/* No layers (density 0, base 64, scale heights of 64 blocks above and 16 below, opacity up to 1),
 * a white tint, start distance 0. Returns MATM_OK or MATM_ERR_ARG (null). */
int32_t matm_fog_settings_default(matm_fog_settings* out);

enum {
    MATM_FOG_SPHERICAL = 1, /* the far dissolve measures a sphere round the eye, not a cylinder (a
                             * cylinder lets a distant peak fade with its base) */
    MATM_FOG_SCENE_MIX = 2  /* mix in the scene's working space. Without it colours are mixed as
                             * the screen will show them (through the tone curve and back), which
                             * is how the sky itself is painted */
};

/* One frame's air: what the host's sky and weather resolved. Colours are what the screen should
 * show (the sky's palette), unless MATM_FOG_SCENE_MIX. */
typedef struct matm_fog_frame {
    float eye[3];              /* the eye, render space */
    float eye_height;          /* the eye's WORLD height (render space may be rebased) */
    float distance_start;      /* the far dissolve into the sky begins here, blocks ... */
    float distance_end;        /* ... and is complete here; <= distance_start = none */
    float exposure;            /* the final pass's exposure, > 0 */
    int32_t flags;             /* MATM_FOG_* */
    float color[3];            /* the sky's colour at the horizon, away from any sunset */
    float haze_scale;          /* scales every layer's density this frame, >= 0 (0 = no height fog) */
    float sun_direction[3];    /* toward the sun, unit */
    float sunset_coverage;     /* how far round from the sun the evening gold reaches (0.5 = overhead) */
    float sunset_gold[3];      /* the gold at the horizon x its strength; 0 = none */
    float twilight_band;       /* 0 .. 1: how strongly the Earth's shadow shows */
    float earth_shadow[3];     /* its colour */
    float earth_shadow_height; /* its edge's height opposite the sun (sine of elevation) */
    float aureole[3];          /* the sky's glow round the sun; 0 = none */
    float aureole_width;       /* its width, 1 - cos of the angle from the sun, > 0 */
    float medium_color[3];     /* the light the medium round the eye scatters toward it */
    float medium_density;      /* its extinction per block, >= 0; 0 = none (the host's weather) */
    float medium_depth;        /* the deepest it reaches, blocks: what veils the sky */
    int32_t tone_mapper;       /* the final pass's tone curve, which colours mixed as the screen shows
                                * them go through and back: 0 ACES, 1 AgX (cenda/render.h
                                * CX_TONEMAPPER_*). Was reserved (0 = ACES, as before). */
    float reserved[2];         /* 0 */
} matm_fog_frame;

/* Floats in the MasonFog uniform block (16 vec4, std140). */
#define MATM_FOG_BLOCK_FLOATS 64

/* Packs the block /shaders/atmosphere/fog.glsl declares, for a host that uploads it itself and
 * for tests. Returns MATM_OK or MATM_ERR_ARG (null, a value outside its range). No GL. */
int32_t matm_fog_block(const matm_fog_settings* settings, const matm_fog_frame* frame,
                       float out[MATM_FOG_BLOCK_FLOATS]);

/* What the fog does to a surface at eye + `to_point` (render space), exactly as the GLSL does:
 * `transmittance` (how much of the surface's own colour arrives) and `light` (what the air adds),
 * so that shown = surface * transmittance + light, in the space the frame mixes in. Includes the
 * far dissolve. For gameplay visibility, CPU-drawn things and tests. Returns MATM_OK or
 * MATM_ERR_ARG. No GL. */
int32_t matm_fog_eval(const matm_fog_settings* settings, const matm_fog_frame* frame, const float to_point[3],
                      float* out_transmittance, float out_light[3]);

/* The optical depth of the height layers alone along eye -> eye + to_point (before max_opacity):
 * the closed form behind matm_fog_eval. Negative on bad input. No GL. */
float matm_fog_layer_depth(const matm_fog_settings* settings, const matm_fog_frame* frame, const float to_point[3]);

typedef struct matm_fog matm_fog;

/* Creates the uniform buffer behind the MasonFog block and binds it to uniform-buffer binding
 * point `binding` (0 .. 35; programs' blocks start at 0, so 0 serves every program even without
 * matm_fog_attach). Its contents are "no fog" until the first update. Needs GL. */
matm_fog* matm_fog_create(int32_t binding);

/* Replaces the look (copied). Returns MATM_OK or MATM_ERR_ARG. No GL. */
int32_t matm_fog_set_settings(matm_fog* fog, const matm_fog_settings* settings);

/* Copies the current look into `out`. Returns MATM_OK or MATM_ERR_ARG. No GL. */
int32_t matm_fog_get_settings(const matm_fog* fog, matm_fog_settings* out);

/* Uploads this frame's block (one glBufferSubData; skipped when nothing changed) and re-binds the
 * buffer to its binding point. The GL_UNIFORM_BUFFER binding is restored. Returns MATM_OK,
 * MATM_ERR_ARG or MATM_ERR_GL. */
int32_t matm_fog_update(matm_fog* fog, const matm_fog_frame* frame);

/* Points `program`'s MasonFog block at the fog's binding point: once per program, after it is
 * linked. A program without the block is left alone. Returns MATM_OK, MATM_ERR_ARG (null,
 * program 0) or MATM_ERR_GL. */
int32_t matm_fog_attach(const matm_fog* fog, uint32_t program);

/* The buffer's GL name. 0 for null. */
uint32_t matm_fog_buffer(const matm_fog* fog);

/* Buffer uploads since creation (an unchanged frame uploads nothing): for the host's profiler
 * and tests. */
int64_t matm_fog_uploads(const matm_fog* fog);

/* Deletes the buffer. Needs the context current. NULL is ignored. */
void matm_fog_destroy(matm_fog* fog);

#ifdef __cplusplus
}
#endif
