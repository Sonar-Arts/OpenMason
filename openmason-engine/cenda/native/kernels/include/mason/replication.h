/* Mason entity replication (mrp_*): what a server tells each player about the world's entities, what a
 * client makes of it, how it moves them smoothly between updates, and how it corrects what it predicted
 * itself (OpenMason #135), consumed by Java via FFM (com.openmason.engine.replication).
 *
 * The host keeps its entities, its connections and the meaning of everything replicated; it sends the
 * bytes made here over its own transport (com.openmason.engine.net), in order.
 *
 *  1. SCHEMA. The host registers per entity type which FIELDS it replicates beyond its pose: integers
 *     and texts, each with the default a fresh copy starts at. Both ends register the same schema; it is
 *     part of the host's protocol version.
 *
 *  2. SERVER. Once a tick the host pushes every entity's pose and fields (mrp_server_tick) and every
 *     VIEWER's (player's) position and range. A viewer is told of an entity when it comes within range,
 *     measured in square cells of the horizontal plane, and until it is `exit_margin` cells beyond it.
 *     It then gets a spawn (the pose, the spawn data and every field that is not at its default), the
 *     fields that change, small moves as deltas and, on a jump and every `resync_ticks`, an absolute
 *     pose. What a viewer is due is written by mrp_server_emit into two streams: the RELIABLE one, which
 *     must arrive, and the DROPPABLE one (deltas), which a backed-up connection may lose: the host then
 *     says so (mrp_server_dropped) and the absolute pose comes early.
 *
 *  3. CLIENT. A MIRROR of what the server told: mrp_client_ingest folds the bytes in, mrp_client_events
 *     lists what the host must do to its copies. The host may hold spawns back while it cannot make
 *     copies (its world is still loading); the mirror keeps them current meanwhile.
 *
 *  4. INTERPOLATION (mrp_interp_*). One copy's motion between snapshots, in memory the host owns.
 *
 *  5. PREDICTION (mrp_predict_*). A seam for what a client simulates itself: numbered commands and the
 *     state predicted after each; the server answers a number with the true state, and on a mismatch
 *     the host rewinds to it and replays the commands the answer did not know yet.
 *
 * THREADS. Any thread, one at a time per object. All data is little-endian and unaligned. */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MRP_ABI_VERSION 1

#define MRP_MAX_FIELDS 8      /* per type */
#define MRP_MAX_TEXT 4096     /* bytes of one text value */
#define MRP_MAX_SPAWN 16384   /* bytes of an entity's spawn data */
#define MRP_MAX_RECORD 65536  /* no record or event is larger: a buffer of this size always suffices */
#define MRP_MAX_AXES 16       /* numbers in a predicted state or command */

enum {
    MRP_OK = 0,
    MRP_ERR_ARG = -1,   /* null pointer, unknown type or viewer, malformed host data */
    MRP_ERR_DATA = -2,  /* received bytes that are not a replication stream of this schema */
    MRP_ERR_SPACE = -3, /* the output buffer cannot hold even the next record */
    MRP_ERR_ALLOC = -4  /* out of memory */
};

/* mrp_field.kind */
enum { MRP_INT = 0, MRP_TEXT = 1 };

/* mrp_field.flags */
enum {
    MRP_FIELD_RESYNC = 1, /* sent again with every absolute pose, changed or not */
    MRP_FIELD_COMMON = 2  /* a text with few different values: one byte each once a viewer has seen it */
};

typedef struct mrp_field {
    int32_t kind;
    int32_t flags;
    int64_t default_int;
    const char* default_text; /* UTF-8; NULL = "" */
} mrp_field;

typedef struct mrp_config {
    double cell_size;       /* of the interest grid, in world units */
    int32_t exit_margin;    /* cells beyond its range a viewer still keeps an entity */
    int32_t resync_ticks;   /* an absolute pose at least this often */
    int32_t dropped_ticks;  /* and at most this long after a lost delta */
    float min_move;         /* a smaller move on every axis is not sent */
    float min_yaw;          /* nor a smaller turn, degrees */
    int32_t reserved;
} mrp_config;

typedef struct mrp_schema mrp_schema;
typedef struct mrp_server mrp_server;
typedef struct mrp_client mrp_client;
typedef struct mrp_predict mrp_predict;

/* MRP_ABI_VERSION of the loaded library. */
int32_t mrp_abi_version(void);

/* Text of the last failure on THIS thread ("" if none). Valid until the next mrp_ call on it. */
const char* mrp_last_error(void);

/* ---- Schema --------------------------------------------------------------------------------- */

mrp_schema* mrp_schema_create(void);
void mrp_schema_destroy(mrp_schema* schema); /* servers and clients keep their own copy */

/* Registers entity type `type` (>= 0) with its fields, in order. */
int32_t mrp_schema_type(mrp_schema* schema, int32_t type, const mrp_field* fields, int32_t count);

/* ---- Server --------------------------------------------------------------------------------- */

mrp_server* mrp_server_create(const mrp_schema* schema, const mrp_config* config);
void mrp_server_destroy(mrp_server* server);

/* Forgets every entity and viewer. */
int32_t mrp_server_clear(mrp_server* server);

/* Where a viewer looks from and how many cells far; range < 0 = it is told nothing for now. New
 * viewers are added. Takes effect with the next tick (or track, reset, resend). */
int32_t mrp_server_viewer(mrp_server* server, int32_t viewer, double x, double z, int32_t range);

/* A viewer whose client starts empty (it joined, or came back): it is told everything in range. */
int32_t mrp_server_viewer_reset(mrp_server* server, int32_t viewer);

/* A viewer whose client lost track: every entity it should know is spawned again, and anything new in range. */
int32_t mrp_server_viewer_resend(mrp_server* server, int32_t viewer);

int32_t mrp_server_viewer_remove(mrp_server* server, int32_t viewer);

/* Entity states, any number after each other: int32 id, int32 type, double x, y, z, float yaw
 * (degrees), then the type's fields in order, an int64 or an int32 length and that many bytes.
 *
 * track: these entities are new; viewers in range are told. A pose that is not finite reads as 0.
 * tick:  one step of the world: interest, then changes. Entities not listed did not change; unknown
 *        ids are ignored, and a pose that is not finite leaves the last one. */
int32_t mrp_server_track(mrp_server* server, const void* states, int32_t bytes);
int32_t mrp_server_tick(mrp_server* server, const void* states, int32_t bytes);

/* The entity is gone. Unknown ids are ignored. */
int32_t mrp_server_untrack(mrp_server* server, int32_t id);

/* Tells one viewer the current value of some fields (bit i = field i) again, e.g. to undo something
 * its client predicted. Nothing if it does not know the entity. */
int32_t mrp_server_resend_fields(mrp_server* server, int32_t viewer, int32_t id, uint32_t fields);

/* Entities about to be spawned somewhere whose spawn data is wanted: fills up to `capacity` ids and
 * returns how many. Answer each with mrp_server_spawn_data and ask again until it returns 0. */
int32_t mrp_server_wanted(mrp_server* server, int32_t* ids, int32_t capacity);

/* Free-form data a copy is made from (at most MRP_MAX_SPAWN bytes), used for the next emit only. */
int32_t mrp_server_spawn_data(mrp_server* server, int32_t id, const void* data, int32_t bytes);

/* Writes everything due into the viewers' streams. Returns how many viewers have something to take. */
int32_t mrp_server_emit(mrp_server* server);

/* The viewers with something to take. Fills up to `capacity` ids, returns how many there are. */
int32_t mrp_server_outgoing(mrp_server* server, int32_t* viewers, int32_t capacity);

/* Takes the next packet's worth of a viewer's stream: whole records, at most `capacity` bytes. Returns
 * the bytes written, 0 when it is empty. Send the reliable stream before the droppable one. */
int32_t mrp_server_take(mrp_server* server, int32_t viewer, int32_t droppable, void* out, int32_t capacity);

/* Something of the droppable stream of the last emit did not go out to this viewer. */
int32_t mrp_server_dropped(mrp_server* server, int32_t viewer);

/* ---- Client --------------------------------------------------------------------------------- */

mrp_client* mrp_client_create(const mrp_schema* schema);
void mrp_client_destroy(mrp_client* client);

/* Forgets everything (the session ended). */
int32_t mrp_client_clear(mrp_client* client);

/* Folds one packet in. MRP_ERR_DATA: the rest of the packet was dropped; the mirror stays usable, but
 * the server should be asked for everything again. Never reads outside `data`, whatever it holds. */
int32_t mrp_client_ingest(mrp_client* client, const void* data, int32_t bytes);

/* What happened to an entity, as mrp_client_events writes it. Each event starts with int32 kind, int32
 * id; what follows is given here. */
enum {
    MRP_EVENT_SPAWN = 1,    /* int32 type, double x, y, z, float yaw, int32 length + spawn data, int32
                             * count, then as FIELD for every field that is not at its default */
    MRP_EVENT_DESPAWN = 2,  /* nothing */
    MRP_EVENT_MOVE = 3,     /* double x, y, z, float yaw: the next snapshot of its motion */
    MRP_EVENT_ABSOLUTE = 4, /* the same, from an absolute pose: it may be a jump */
    MRP_EVENT_FIELD = 5     /* int32 field, int32 kind, then an int64 or an int32 length and bytes */
};

/* Lists what happened, oldest first, as whole events. `spawns` 0 holds new entities back. Returns the
 * bytes written, 0 = nothing (more) to do. */
int32_t mrp_client_events(mrp_client* client, int32_t spawns, void* out, int32_t capacity);

/* The host could not make this entity's copy yet: its spawn is listed again later, as it is then. */
int32_t mrp_client_defer(mrp_client* client, int32_t id);

/* Moves received for entities never spawned here. A few are normal, many mean a spawn was lost. */
int64_t mrp_client_unknown_moves(const mrp_client* client);

/* ---- Interpolation -------------------------------------------------------------------------- */

/* Plays snapshots back as segments of one expected period each. One that arrives while a segment is
 * playing waits its turn, so a burst plays out evenly; when `catch_up` or more wait, segments play in
 * half the time. When none comes, the motion runs on past the last one by up to `overshoot` of a
 * period, then eases back onto it. Yaw and pitch are degrees; yaw turns the short way round. */
typedef struct mrp_interp_config {
    int64_t period_ns;
    float overshoot;       /* 0..1 of a period */
    int32_t catch_up;      /* waiting snapshots */
    double snap_distance;  /* an absolute pose further than this from the copy is a jump: no slide */
} mrp_interp_config;

/* Size of the state in bytes: zeroed or not, aligned to 8, owned and freely copied by the host. */
int32_t mrp_interp_size(void);

int32_t mrp_interp_init(void* state, const mrp_interp_config* config);

/* Starts over at rest here. */
int32_t mrp_interp_seed(void* state, double x, double y, double z, float yaw, float pitch, int64_t now_ns);

/* The next snapshot; `shown_*` is where the copy is displayed now (it may have been moved by
 * something else), where a new segment starts from. `absolute` = it may be a jump. A NaN pitch keeps
 * the last. Returns 1 when it jumped: the host puts the copy there at once; else 0. */
int32_t mrp_interp_receive(void* state, double x, double y, double z, float yaw, float pitch, double shown_x,
                           double shown_y, double shown_z, float shown_yaw, int32_t absolute, int64_t now_ns);

/* Where the copy is at `now_ns`: x, y, z, yaw, pitch. Returns 0 before the first snapshot. */
int32_t mrp_interp_sample(void* state, int64_t now_ns, double out[5]);

/* The newest snapshot received, played or not. Returns 0 before the first. */
int32_t mrp_interp_latest(const void* state, double out[5]);

/* ---- Prediction ----------------------------------------------------------------------------- */

/* Keeps the last `capacity` commands. States hold `state_axes` numbers, commands `command_axes`
 * (0..MRP_MAX_AXES); two states are the same when no axis differs by more than `tolerance`. */
mrp_predict* mrp_predict_create(int32_t capacity, int32_t state_axes, int32_t command_axes, double tolerance);
void mrp_predict_destroy(mrp_predict* predict);

/* Forgets every command (the state was set, not predicted). Numbers go on; older ones are answered OLD. */
int32_t mrp_predict_reset(mrp_predict* predict);

/* A command was carried out here, with this state after it. Returns its number (1, 2, ...). */
int32_t mrp_predict_push(mrp_predict* predict, const double* command, const double* state);

enum {
    MRP_ACK_OLD = 0,   /* already answered, or from before a reset: nothing to do */
    MRP_ACK_MATCH = 1, /* predicted right */
    MRP_ACK_REWIND = 2 /* go back to the server's state, then replay */
};

/* The server's state after command `number`. Returns MRP_ACK_* or an error (a number never given). */
int32_t mrp_predict_ack(mrp_predict* predict, int32_t number, const double* state);

/* After MRP_ACK_REWIND: the next command to carry out again and the state predicted for it before.
 * Returns its number, 0 = done. Answer with mrp_predict_replayed. */
int32_t mrp_predict_replay(mrp_predict* predict, double* command, double* state);
int32_t mrp_predict_replayed(mrp_predict* predict, const double* state);

#ifdef __cplusplus
}
#endif
