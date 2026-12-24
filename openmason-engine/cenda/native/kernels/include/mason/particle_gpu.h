/* Mason GPU particles, code side (mpg_*): one particle effect in, the GLSL compute kernels that spawn,
 * simulate and cull it out. Consumed by Java via FFM
 * (com.openmason.engine.rendering.particles.ParticleGpuCodegen).
 *
 * The effect's constants are written into the source (shape, ranges, colour and size keys, fade,
 * collision response, sub-emitters) and its compiled stage programs - the very instructions the CPU's
 * FxVm interprets - are translated one by one: a register is a local, LOAD / STORE a particle's
 * field, RANDOM the particle's own PCG stream. Only per-frame values and spawn records travel at run time.
 *
 * A pool's frame: prep_sim, simulate (indirect), spawn, prep_sub, subspawn (indirect), prep_pack, pack
 * (indirect), prep_draw; reset empties it. pack culls and writes draw records: into the pool's own
 * buffer, far side of the split plane from the start and near side from the end, or in merged mode into a
 * shared buffer with a sort key. The merged kernels sort every alpha-blended particle of a system back to
 * front: merged_begin, cpu_keys, sort_pad, sort_local, sort_global, gather, merged_draw.
 *
 * SUB-EMITTERS stay on the GPU: a target pool has an inbox, parents append children to it where the
 * trigger happens, and its subspawn expands them in the same frame.
 *
 * Contract notes: no GL, any thread (the returned text is per thread, valid until the thread's next
 * call). Lives in libcenda_kernels with its OWN handshake (mpg_abi_version). Kernels follow
 * mason/compute.h, which compiles them.
 */
#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MPG_ABI_VERSION 1

/* Threads of the per-particle kernels, and what one sort_local group sorts in shared memory. */
#define MPG_LOCAL 64
#define MPG_SORT_BLOCK 1024

/* `ctl`, a pool's int counters. */
enum {
    MPG_C_DEAD = 0, MPG_C_IN = 1, MPG_C_OUT = 2, MPG_C_BEHIND = 3, MPG_C_FRONT = 4, MPG_C_EVENTS = 5,
    MPG_C_DROPPED = 6, MPG_C_SIZE = 8
};
/* `args`, a pool's indirect commands (uint). */
enum { MPG_A_SIM = 0, MPG_A_SUB = 3, MPG_A_PACK = 6, MPG_A_DRAW_BEHIND = 9, MPG_A_DRAW_FRONT = 13, MPG_A_SIZE = 17 };
/* `mctl` and `margs`, the merged sort's. */
enum { MPG_M_COUNT = 0, MPG_M_BEHIND = 1, MPG_M_SIZE = 4 };
enum { MPG_MA_DRAW_BEHIND = 0, MPG_MA_DRAW_FRONT = 4, MPG_MA_SIZE = 8 };

enum { MPG_POINT = 0, MPG_SPHERE = 1, MPG_BOX = 2, MPG_DISC = 3 };
enum { MPG_BIRTH = 0, MPG_DEATH = 1, MPG_COLLISION = 2, MPG_TRAIL = 3 };

/* Instructions: opcode, then its operands (registers, columns, constants, curves). */
enum {
    MPG_OP_CONST = 0, MPG_OP_DT, MPG_OP_WINDX, MPG_OP_WINDY, MPG_OP_WINDZ, MPG_OP_EAGE, MPG_OP_RANDOM, MPG_OP_LOAD,
    MPG_OP_STORE, MPG_OP_BCAST, MPG_OP_ADD, MPG_OP_SUB, MPG_OP_MUL, MPG_OP_DIV, MPG_OP_MIN, MPG_OP_MAX, MPG_OP_NEG,
    MPG_OP_ABS, MPG_OP_SQRT, MPG_OP_SIN, MPG_OP_COS, MPG_OP_EXP, MPG_OP_FLOOR, MPG_OP_SAFEINV, MPG_OP_LERP,
    MPG_OP_CLAMP, MPG_OP_CURVE, MPG_OP_NOISE, MPG_OP_CURL, MPG_OP_COLLIDE, MPG_OP_TRAIL, MPG_OP_OUTRATE, MPG_OP_COUNT
};
#define MPG_COLUMNS 12 /* px py pz vx vy vz age inv_life rot spin size0 size1, then the custom ones */

/* A compiled stage: a part run once per step, then a part run per particle. */
typedef struct mpg_program {
    const int32_t* uniform_code;
    const int32_t* lane_code;
    const float* constants;
    const float* curve_keys;      /* (t, value) pairs of every curve, one after another */
    const int32_t* curve_lengths; /* floats of each curve */
    int32_t uniform_length;
    int32_t lane_length;
    int32_t constant_count;
    int32_t curve_count;
    int32_t uniform_registers;
    int32_t lane_registers;
} mpg_program;

typedef struct mpg_effect {
    const char* name;           /* for messages and the source's first line */
    const float* color_t;       /* ascending life fractions */
    const float* color_rgba;    /* 4 per key */
    const float* size_t_keys;   /* NULL = constant 1 */
    const float* size_v;
    const int32_t* sub_trigger; /* MPG_BIRTH .. MPG_TRAIL */
    const int32_t* sub_count;
    const float* sub_rate;      /* MPG_TRAIL: per second */
    const float* sub_inherit;
    const float* custom_defaults;
    const mpg_program* update;
    const mpg_program* spawn;   /* NULL = none */
    int32_t color_count;
    int32_t size_count;
    int32_t sub_emitters;
    int32_t custom_count;
    int32_t capacity;           /* particles in the pool, a power of 2 */
    int32_t shape;              /* MPG_POINT .. MPG_DISC */
    float radius;
    float half[3];
    float direction[3];
    float cos_spread;
    float speed_min, speed_span;
    float life_min, life_span;
    float start_size_min, start_size_span;
    float end_size_min, end_size_span;
    float rotation_min, rotation_span;
    float spin_min, spin_span;
    float color_jitter;
    float fade_in, fade_out, inv_fade_in, inv_fade_out;
    float additive;
    float softness;
    float stretch;              /* seconds of trail, 0 = not stretched along the velocity */
    int32_t stretched;          /* 1 = along the velocity, whatever the stretch */
    int32_t flags;              /* vertex format flags: emissive, orientation */
    int32_t textured;
    int32_t animate;
    int32_t frame_count;
    int32_t first_frame;        /* the frame code when not textured */
    int32_t collides;
    float bounce, friction;
    float collision_step;       /* blocks per sub-step */
    float impact_speed;         /* blocks/s from which a hit counts */
} mpg_effect;

int32_t mpg_abi_version(void);
const char* mpg_last_error(void);

/* Ints an instruction takes, its opcode included; 0 for an unknown opcode. */
int32_t mpg_op_length(int32_t opcode);

/* The GLSL of one kernel of an effect's pool, or NULL: an unknown kernel, or an effect the GPU cannot
 * run (an instruction only emitters have, a constant that is not finite). */
const char* mpg_source(const mpg_effect* effect, const char* kernel);

/* The GLSL of one kernel of the shared sort, or NULL. */
const char* mpg_merged_source(const char* kernel);

#ifdef __cplusplus
}
#endif
