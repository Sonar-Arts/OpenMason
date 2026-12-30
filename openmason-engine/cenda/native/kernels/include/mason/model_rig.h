/* Mason model rigging (med_*, OpenMason #206): what hangs on a model that is edited, beside its mesh (mason/model_edit.h).
 *
 *   BONES         joints with a head, a turn and a tail. Parts and bones are one hierarchy: either may hang from the other. What
 *                 hangs from a bone follows its tail.
 *   SOCKETS       named places other models are put at, in the space of the model at rest.
 *   WEIGHTS       how much each vertex of a part follows which joint (a bone or a part). A vertex without any follows its part.
 *   SHAPE KEYS    named sets of vertex moves, in the space of the model.
 *   VERTEX GROUPS named sets of vertices, each with a weight.
 *
 * They belong to the med_model: a med_snapshot holds them, so one history undoes them with the mesh, and they follow every edit of it.
 *
 * VERTICES are a part's own, by their number in med_part_geometry. An edit that gives a part other vertices carries its rows along: a
 * vertex that was there before keeps its own, a new one takes those of the nearest old one. A part that goes takes its weights and rows
 * with it; the keys and groups themselves stay.
 *
 * JOINTS are named by id. Weights on one that is gone stay until the model is written: undo brings the bone back with them.
 *
 * NAMES of shape keys and groups are looked up exactly first, then whatever their case. A refused edit changes nothing, and
 * med_last_error says why in words for a user.
 *
 * Everything else, as POINTERS, THREADS, ERRORS and med_change, is as in model_edit.h. The flags here are MED_BONES, MED_WEIGHTS and MED_KEYS. */
#pragma once

#include "cenda/model.h"
#include "cenda/model_mask.h"
#include "cenda/rig.h"
#include "mason/model_edit.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- Bones ------------------------------------------------------------------------------------------------------------ */

int32_t med_bone_count(const med_model* m);
int32_t med_bone_at(const med_model* m, int32_t bone, co_bone* out);
/* Adds one, or changes the one with this id. Returns its place in the list. Parts that hang from it move along. */
int32_t med_bone_put(med_model* m, const co_bone* bone, med_change* change);
/* Bones that hung from it have no parent then. */
int32_t med_bone_remove(med_model* m, int32_t bone, med_change* change);
/* parent: a bone or a part, NULL = none. MED_NONE when it is the bone itself or one that hangs from it. */
int32_t med_bone_attach(med_model* m, int32_t bone, const char* parent, med_change* change);
/* Hangs a part from a bone: the bone's tail goes to where the part is, and the part stays there. MED_NONE when it hung from it already. */
int32_t med_bone_bind(med_model* m, int32_t bone, int32_t part, med_change* change);
/* Where it is: the matrix of its head, or of its tail. */
int32_t med_bone_frame(med_model* m, int32_t bone, int32_t tail, float out[16]);

/* ---- Sockets ---------------------------------------------------------------------------------------------------------- */

int32_t med_socket_count(const med_model* m);
int32_t med_socket_at(const med_model* m, int32_t socket, co_attachment* out);
/* Adds one, or changes the one with this id: it is the last of the list then. Returns its place. */
int32_t med_socket_put(med_model* m, const co_attachment* socket, med_change* change);
int32_t med_socket_remove(med_model* m, int32_t socket, med_change* change);
/* One in the middle of a face, its +Z out of it, that belongs to the face's part. Returns its place. */
int32_t med_socket_on_face(med_model* m, int32_t face, const char* id, med_change* change);

/* ---- Weights ---------------------------------------------------------------------------------------------------------- */

/* Vertices of the part that have weights. */
int32_t med_weighted_vertices(const med_model* m, int32_t part);
/* Of one vertex, heaviest first. Writes up to `capacity`, returns how many there are. */
int32_t med_weights_at(const med_model* m, int32_t part, int32_t vertex, const char** joints, float* weights, int32_t capacity);
int32_t med_weights_set(med_model* m, int32_t part, int32_t vertex, const char* const* joints, const float* weights, int32_t count,
                        med_change* change);
/* What each of the part's vertices has of this joint, 0 .. 1; one without weights has 1 of its own part. floats. */
int32_t med_weights_of(med_model* m, int32_t part, const char* joint);

/* Each works on the given parts and returns how many vertices, for prune how many weights, it wrote or took away.
 * bind: by the distance to the bones (NULL = all of them) at rest, replacing what the parts had. falloff 0: all to the nearest one; max_joints 0:
 * any number a vertex (cr_skin_auto_weights). */
int32_t med_weights_bind(med_model* m, const int32_t* parts, int32_t part_count, const int32_t* bones, int32_t bone_count, float falloff,
                         float min_weight, int32_t max_joints, med_change* change);
int32_t med_weights_clear(med_model* m, const int32_t* parts, int32_t part_count, med_change* change);
int32_t med_weights_normalize(med_model* m, const int32_t* parts, int32_t part_count, med_change* change);
int32_t med_weights_prune(med_model* m, const int32_t* parts, int32_t part_count, float below, med_change* change);
/* Across the plane axis = 0 (0 X, 1 Y, 2 Z) of the model, from the side of this sign. The parts are taken together, and joints
 * swap with their partners by name (med_mirrored_name): bones with bones, parts with parts. */
int32_t med_weights_mirror(med_model* m, const int32_t* parts, int32_t part_count, int32_t axis, int32_t from_sign, float tolerance,
                           med_change* change);
/* A dab with a round brush at a place of the model, on the parts that show. mode: CR_PAINT_*. */
int32_t med_weights_paint(med_model* m, const int32_t* parts, int32_t part_count, const float center[3], float radius, const char* joint,
                          int32_t mode, float strength, med_change* change);

/* The name on the other side: arm_l - arm_r, LeftLeg - RightLeg. NULL when it has no side. Valid until the next call on this thread. */
const char* med_mirrored_name(const char* name);

/* ---- Shape keys --------------------------------------------------------------------------------------------------------- */

typedef struct med_key {
    const char* name;
    float value, low, high; /* the value it has by itself, and its limits */
    int32_t rows, parts;    /* moved vertices, over how many parts */
} med_key;

/* Limits stay within this, on both sides of 0. */
#define MED_KEY_LIMIT 10.0f

int32_t med_key_count(const med_model* m);
int32_t med_key_at(const med_model* m, int32_t key, med_key* out);
int32_t med_key_find(const med_model* m, const char* name); /* its place, or MED_NONE */
/* What it does to the n-th of its parts, of `parts`. */
typedef struct med_moves {
    const char* part; /* its id */
    const int32_t* vertices;
    const float* moves;
    const float* normals; /* may be NULL */
    int32_t count;
} med_moves;
int32_t med_key_moves(const med_model* m, int32_t key, int32_t n, med_moves* out);
/* A new one at the end, that moves nothing. Returns its place. */
int32_t med_key_add(med_model* m, const char* name, float value, float low, float high, med_change* change);
/* What it does to a part: a move for each vertex, and of its normal (may be NULL). merge: beside what it did to others of the part. */
int32_t med_key_set(med_model* m, int32_t key, int32_t part, const int32_t* vertices, const float* moves, const float* normals, int32_t count,
                    int32_t merge, med_change* change);
int32_t med_key_rename(med_model* m, int32_t key, const char* name, med_change* change);
int32_t med_key_limit(med_model* m, int32_t key, float value, float low, float high, med_change* change);
int32_t med_key_move(med_model* m, int32_t key, int32_t to, med_change* change); /* to another place in the list */
int32_t med_key_remove(med_model* m, int32_t key, med_change* change);

/* Making one by moving vertices: `begin` remembers where they are, `capture` makes the moves since then a key and puts the vertices back.
 * replace: into one of that name. It fails when none moved, or when a part has other vertices by now. No snapshot holds what was begun. */
int32_t med_key_begin(med_model* m);
int32_t med_key_begun(const med_model* m);
void med_key_cancel(med_model* m); /* the vertices stay where they are */
int32_t med_key_capture(med_model* m, const char* name, int32_t replace, med_change* change); /* its place */

/* The keys for the corners of the derived mesh, to draw with (mmd_mesh_morphs). The caller destroys it. NULL without any key. */
cr_morphs* med_key_targets(med_model* m);

/* ---- Vertex groups ------------------------------------------------------------------------------------------------------- */

typedef struct med_group {
    const char* name;
    int32_t rows, parts;
} med_group;

int32_t med_group_count(const med_model* m);
int32_t med_group_at(const med_model* m, int32_t group, med_group* out);
int32_t med_group_find(const med_model* m, const char* name);
/* Its vertices in the n-th of its parts, ascending. */
typedef struct med_members {
    const char* part; /* its id */
    const int32_t* vertices;
    const float* weights;
    int32_t count;
} med_members;
int32_t med_group_members(const med_model* m, int32_t group, int32_t n, med_members* out);
int32_t med_group_add(med_model* m, const char* name, med_change* change);
/* weights NULL = `weight` for all. Within 0 .. 1. Returns how many it wrote. */
int32_t med_group_assign(med_model* m, int32_t group, int32_t part, const int32_t* vertices, const float* weights, float weight, int32_t count,
                         med_change* change);
/* vertices NULL = all of the part. Returns how many were in it. */
int32_t med_group_unassign(med_model* m, int32_t group, int32_t part, const int32_t* vertices, int32_t count, med_change* change);
int32_t med_group_rename(med_model* m, int32_t group, const char* name, med_change* change);
int32_t med_group_move(med_model* m, int32_t group, int32_t to, med_change* change);
int32_t med_group_remove(med_model* m, int32_t group, med_change* change);

/* Vertices of the mesh as those of the parts they come from: results = (part, vertex) pairs, ascending. Returns how many pairs. */
int32_t med_part_vertices(med_model* m, const int32_t* vertices, int32_t count);
/* The vertices of the mesh that are in the group, with a weight above 0: results, ascending. */
int32_t med_group_vertices(med_model* m, int32_t group);
/* Which triangles of an index buffer over the corners of the derived mesh are in which group, to hide them (cenda/model_mask.h). keys: one a triangle;
 * none leaves the run of its key. The caller destroys it. NULL without any group. */
co_mask_plan* med_group_mask(med_model* m, const int32_t* indices, int32_t index_count, const int32_t* keys);

/* ---- Files ---------------------------------------------------------------------------------------------------------------- */

/* All of the above from a document, for the parts the model has. Bones alone: before the parts, which may hang from them. */
int32_t med_rig_load_bones(med_model* m, const co_doc* doc, med_change* change);
int32_t med_rig_load(med_model* m, const co_doc* doc, med_change* change);
/* Into a document, with the rows by the parts' own vertices (one that is written with other vertices renumbers them). Weights on joints that are
 * gone are left out. */
int32_t med_rig_save(med_model* m, co_doc* doc);

#ifdef __cplusplus
}
#endif
