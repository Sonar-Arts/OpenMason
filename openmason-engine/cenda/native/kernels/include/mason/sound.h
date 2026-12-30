/* Mason sound (msnd_*): what decides which sound plays, over the mixer of cenda/audio.h (OpenMason #221). Sounds by name,
 * the sounds of an asset as data, loops, long ambience, delayed sounds, emitters, footsteps, music by scene, the
 * listener and the volumes. Consumed by Java via FFM (com.openmason.engine.audio.SoundSystem).
 *
 * The HOST says what happens where (msnd_play_event), which music fits (msnd_music_update) and brings the bytes of files:
 * this library never opens one. Where it needs a file it says so and is called again:
 *
 *   ASSETS. msnd_play_event of an asset nobody defined answers MSND_UNKNOWN. The host then hands over the asset's sounds
 *   (msnd_define), brings each sample msnd_define_next asks for, and plays the event again. An asset that is not ready is
 *   simply not defined, so it is asked for again next time.
 *
 *   MUSIC. msnd_music_update answers 1 with a track the scene still needs; the host loads it and calls again.
 *
 * RANDOM. A sound picked from several, then its pitch, are drawn from ONE generator per system, in this order, and
 * only where there is something to choose. It draws like Java's ThreadLocalRandom, so that runs recorded before the
 * port compare (msnd_seed).
 *
 * SILENCE. Until msnd_open succeeds, and after msnd_close, every call is a no-op. What went wrong while playing (an
 * unknown sound, a sample that cannot be decoded) is kept as a line of text, once per name: msnd_update says how many
 * wait, msnd_warning takes one.
 *
 * THREADS. Any thread, any time, except msnd_destroy. Samples are decoded on the thread that brings them, while others
 * play. The answers of msnd_music_* that are pointers belong to the one thread that calls these. A msnd_stride belongs to
 * its owner. Strings are UTF-8. Positions are the mixer's: floats near the listener. */
#pragma once

#include <stdint.h>

#include "cenda/audio.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MSND_ABI_VERSION 1

enum {
    MSND_OK = 0,
    MSND_ERR_ARG = -1,
    MSND_ERR_CLOSED = -2, /* msnd_open has not succeeded */
    MSND_ERR_DATA = -3,   /* the bytes are not audio */
    MSND_ERR_DEVICE = -4, /* no device could be opened */
    MSND_ERR_ALLOC = -5,
    MSND_UNKNOWN = -6     /* msnd_play_event: define the asset, then play again */
};

/* What each bus of the mixer is for. Bus 0 is the master. */
enum { MSND_BUS_MASTER = 0, MSND_BUS_SFX = 1, MSND_BUS_MUSIC = 2, MSND_BUS_AMBIENT = 3, MSND_BUS_UI = 4 };

/* msnd_load, msnd_is_loaded */
enum {
    MSND_SOUND = 0, /* decoded when loaded */
    MSND_MUSIC = 1  /* decoded while it plays; its names are apart from those of sounds */
};

/* msnd_play, msnd_play_event */
enum { MSND_LOOP = CA_PLAY_LOOP, MSND_SPATIAL = CA_PLAY_SPATIAL };

/* msnd_set_volume: a value that is not a number changes nothing. */
enum {
    MSND_VOLUME_MASTER = 0,      /* the player's, 0..1 */
    MSND_VOLUME_ENVIRONMENT = 1, /* times the master, 0..1: everything quieter, under water for example */
    MSND_VOLUME_MUSIC = 2,       /* 0..1 */
    MSND_VOLUME_LOW_PASS = 3     /* Hz: effects and ambience are muffled above it, music and UI are not; 0 = off */
};

typedef struct msnd_system msnd_system;

int32_t msnd_abi_version(void);
/* Text of the last failure on THIS thread. */
const char* msnd_last_error(void);

/* A system without a device; NULL when out of memory. */
msnd_system* msnd_create(void);
void msnd_destroy(msnd_system* system); /* NULL is ignored */

/* Opens the mixer (CA_DEVICE_*, rate as in ca_engine_create). MSND_OK when it is open already. */
int32_t msnd_open(msnd_system* system, int32_t device_mode, int32_t sample_rate);
/* Stops the device and forgets sounds, assets, loops and what music was loaded; volumes, playlists, emitters stay. */
void msnd_close(msnd_system* system);
int32_t msnd_is_open(msnd_system* system);

/* Once per frame: frees what is no longer heard. Returns how many warnings wait. */
int32_t msnd_update(msnd_system* system);
/* Takes the oldest warning (cut to `capacity`, with its 0). Returns 1, or 0 when there is none. */
int32_t msnd_warning(msnd_system* system, char* out, int32_t capacity);
/* Device, voices, loaded sounds, as text of several lines. Returns the length without the 0; out is cut to capacity. */
int32_t msnd_summary(msnd_system* system, char* out, int32_t capacity);

/* Loads (or replaces) a sound: WAV, FLAC, MP3, Ogg Vorbis. */
int32_t msnd_load(msnd_system* system, const char* name, int32_t kind, const void* bytes, int64_t length);
int32_t msnd_is_loaded(msnd_system* system, const char* name, int32_t kind);

/* Plays a sound; the voice, or 0 when nothing plays. A higher priority survives when voices run out. */
uint64_t msnd_play(msnd_system* system, const char* name, int32_t bus, int32_t flags, int32_t priority, float volume,
                   float pitch, float x, float y, float z);
/* fade in seconds; 0 = cut */
int32_t msnd_stop(msnd_system* system, uint64_t voice, float fade);
int32_t msnd_is_playing(msnd_system* system, uint64_t voice);

/* A looping ambience at this volume from now on, started when needed. At 0 it pauses, and goes on from there. */
int32_t msnd_loop(msnd_system* system, const char* name, float volume);
/* Long ambience once (thunder): outranks effects. Returns 1 when it plays. */
int32_t msnd_ambient(msnd_system* system, const char* name, float volume, float pitch);

/* ---- the sounds of an asset -------------------------------------------------------------------------------------- */

typedef struct msnd_sound {
    const char* event;    /* "step", "break", "hurt", ... Several of one event: one is picked each time */
    const char* file;     /* a sample inside the asset, or NULL / blank */
    const char* checksum; /* of that sample; blank = none known */
    const char* resource; /* else a sample of the host, by path */
    float volume;
    float pitch_min, pitch_max;
    int32_t variation;    /* 0 = always pitch 1 */
    int32_t reserved;
} msnd_sound;

/* Begins the definition of an asset; `owner` names it in warnings. Returns a number for the calls below, or an error.
 * Assets that use the same sample (by path or checksum) share it. */
int32_t msnd_define(msnd_system* system, const char* asset, const char* owner, const msnd_sound* sounds, int32_t count);
/* The number of the next sound whose sample is not loaded yet, for msnd_define_sample; -1 = the asset is defined. A sound
 * whose sample did not come is left out. */
int32_t msnd_define_next(msnd_system* system, int32_t definition);
int32_t msnd_define_sample(msnd_system* system, int32_t definition, const void* bytes, int64_t length);

/* 1 = played, 0 = the asset has no such event, MSND_UNKNOWN. `volume` scales the sound's own; x y z with MSND_SPATIAL. */
int32_t msnd_play_event(msnd_system* system, const char* asset, const char* event, int32_t flags, float x, float y,
                        float z, float volume);
/* Forgets the assets whose name starts with `prefix` (they were reloaded). */
int32_t msnd_forget(msnd_system* system, const char* prefix);

/* ---- later, and again and again ---------------------------------------------------------------------------------- */

/* Long ambience made at `emitted`, `distance` blocks away: it plays when its sound has travelled here. Two that arrive
 * less than `merge` seconds apart are heard as one, the louder. Seconds of the host's clock. Returns how many wait. */
int32_t msnd_delay(msnd_system* system, double emitted, double distance, double merge, const char* name, float volume,
                   float pitch);
/* Plays what has arrived; returns how many. */
int32_t msnd_delay_due(msnd_system* system, double now);
int32_t msnd_delay_clear(msnd_system* system);

/* A sound repeated every `interval` seconds at a place in the world. Returns its id (> 0). */
int32_t msnd_emitter_add(msnd_system* system, const char* name, float x, float y, float z, float interval, float volume);
int32_t msnd_emitter_remove(msnd_system* system, int32_t emitter);
/* The origin is where the mixer's 0 0 0 lies in the world. */
int32_t msnd_emitters_update(msnd_system* system, float seconds, double origin_x, double origin_y, double origin_z);
/* x y z of up to `capacity` emitters; returns how many there are. */
int32_t msnd_emitters(msnd_system* system, float* out, int32_t capacity);

/* A walker's footsteps: one for each stride of ground covered. Memory of the host; starts with msnd_stride_init. */
typedef struct msnd_stride {
    float length;
    float last_x, last_z;
    float since_step;
    int32_t has_last;
    int32_t grace; /* updates off the ground that still count as walking */
} msnd_stride;

/* The stride of a body this long, and how loud a body this tall steps. */
float msnd_stride_length(float body_length);
float msnd_stride_volume(float standing_height);
int32_t msnd_stride_init(msnd_stride* stride, float length);
/* Once per update of the walker. 1 = a step falls. Swimming has none; more than 1.5 blocks at once is no walking. */
int32_t msnd_stride_update(msnd_stride* stride, float x, float z, int32_t grounded, int32_t swimming);

/* ---- music ------------------------------------------------------------------------------------------------------- */

typedef struct msnd_track {
    const char* name;
    const char* path; /* the host's; only handed back */
} msnd_track;

/* Plays a track once; what played before fades out. */
int32_t msnd_music_play(msnd_system* system, const char* name);
int32_t msnd_music_stop(msnd_system* system);
/* 0 once a track has ended */
int32_t msnd_music_playing(msnd_system* system);

/* The tracks of a scene, one after the other and round again. Coming back to a scene goes on with its next track. */
int32_t msnd_music_playlist(msnd_system* system, const char* scene, const msnd_track* tracks, int32_t count);
int32_t msnd_music_enable(msnd_system* system, int32_t on);
int32_t msnd_music_enabled(msnd_system* system);
/* Once per frame: the scene's music plays, NULL or a scene without tracks is silence. 1 = the host must load the track
 * in name and path (msnd_load) and call again. */
int32_t msnd_music_update(msnd_system* system, const char* scene, const char** name, const char** path);
/* The same for the tracks of a scene that is not on yet. */
int32_t msnd_music_preload(msnd_system* system, const char* scene, const char** name, const char** path);
/* The scene whose music is on, or NULL. */
const char* msnd_music_scene(msnd_system* system);

/* ---- the listener, volumes --------------------------------------------------------------------------------------- */

/* position, forward, up: 9 floats */
int32_t msnd_listener(msnd_system* system, const float* placement);
/* Heard at once in everything that plays. Costs nothing while the value stays the same. */
int32_t msnd_set_volume(msnd_system* system, int32_t which, float value);
float msnd_volume(msnd_system* system, int32_t which);

/* ---- tests and tools --------------------------------------------------------------------------------------------- */

/* CA_DEVICE_OFFLINE: mixes `frames` stereo frames. */
int32_t msnd_render(msnd_system* system, float* out, int32_t frames);
/* The generator's state and what is added to it at each draw (0 = the usual). */
int32_t msnd_seed(msnd_system* system, uint64_t state, uint64_t step);
/* Told of every command after it was submitted; NULL = nobody. It must not call the system. */
typedef void (*msnd_tap_fn)(void* user, const ca_command* commands, int32_t count);
int32_t msnd_tap(msnd_system* system, msnd_tap_fn tap, void* user);

#ifdef __cplusplus
}
#endif
