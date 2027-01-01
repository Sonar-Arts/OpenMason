/* Mason model loading (mml_*): a model ready to draw from an .omo document (OpenMason #196). The one place that knows how; games
 * reach it through Java's EntityModelLoader, the editor calls it itself.
 *
 * FACES      A face is a run of triangles with one face id; a part draws those of its range, in the order of their ids. A model
 *            without parts gets one at rest ("synthetic:root"), named after the model, so that clips made for it still bind.
 * MATERIALS  Only those a face uses. The base colour multiplies the picture; a colour alone has a white pixel to multiply. A
 *            face whose material has neither is not `lit`: the lit pass leaves it out. With MML_BARE nothing is left out: such faces get
 *            the material MML_OWN_TEXTURE, which is the model's own texture (texture.omt), or white.
 * NORMALS    One for each vertex, octahedral (model_shading.h), parts shaded apart. (-32768, -32768) marks a corner of a flat face:
 *            the shader takes the drawn face's own. None when nothing is smooth.
 * VERTICES   A vertex moves with one part. One that two parts draw is doubled, with everything that belongs to it; the copies follow
 *            the authored vertices.
 * RIG        Joint i is part i, the bones follow. Weights are stored by part and its own vertices.
 * GROUPS     Vertex groups reorder the triangles inside each run of one part and one material (model_mask.h), so the ranges of the
 *            faces stay true. The indices are the reordered ones.
 *
 * A model never changes, so any number of threads may read it. What a function points to belongs to the model. Strings are UTF-8.
 * No GL. mml_last_error is the calling thread's. */
#pragma once

#include <stdint.h>

#include "cenda/model.h"
#include "cenda/model_mask.h"
#include "cenda/rig.h"
#include "cenda/socket.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MML_ABI_VERSION 2

typedef struct mml_model mml_model;

int32_t mml_abi_version(void);
const char* mml_last_error(void);

enum { MML_BARE = 1 }; /* a model being made: a face without a picture shows nevertheless */
#define MML_OWN_TEXTURE (-1)

/* NULL when it has no mesh, contradicts itself or has a picture nobody can read. The document may go afterwards. */
mml_model* mml_load(const co_doc* doc, uint32_t flags);
/* The same from the bytes of an .omo archive. */
mml_model* mml_read(const uint8_t* omo, int64_t size, uint32_t flags);
void mml_destroy(mml_model* model);

typedef struct mml_face {
    int32_t part;
    int32_t face; /* its id in the document */
    int32_t material;
    int32_t first; /* index range */
    int32_t count;
    int32_t lit; /* 0 / 1 */
} mml_face;

/* Everything a mesh is made of. */
typedef struct mml_mesh {
    const float* positions;   /* 3 for each vertex, at rest */
    const float* uvs;         /* 2 for each vertex */
    const int32_t* indices;
    const int16_t* normals;   /* 2 for each vertex, or NULL: every corner is flat */
    const int32_t* parts;     /* the part each vertex moves with */
    const uint32_t* skin_ranges; /* cr_skin_pack */
    const uint16_t* influences;
    const mml_face* faces;    /* part by part */
    int32_t vertex_count;
    int32_t index_count;
    int32_t influence_count;
    int32_t face_count;
    int32_t part_count;
    int32_t joint_count;
    int32_t material_count;
    int32_t has_uvs;          /* 0: the document has none, they are all 0 */
    float low[3], high[3];    /* what the indices use */
} mml_mesh;

int32_t mml_mesh_get(const mml_model* model, mml_mesh* out);

/* The joints as the rig was made of them. ids and names (each may be NULL) get one string for each. */
const cr_joint_desc* mml_joints(const mml_model* model, const char* const** ids, const char* const** names);

/* The authored weights, by vertex: row r is vertices[r] with [offsets[r], offsets[r + 1]) of joints and weights. Returns the rows. */
int32_t mml_weights(const mml_model* model, const int32_t** vertices, const int32_t** offsets, const int32_t** joints,
                    const float** weights);

typedef struct mml_material {
    const char* name;
    const uint8_t* rgba; /* rows top first */
    int32_t id;
    int32_t width, height;
    int32_t has_color;   /* 0: color is white because the document says nothing */
    float color[4];
} mml_material;

/* In the order of their ids. */
int32_t mml_material_get(const mml_model* model, int32_t index, mml_material* out);

/* A socket: a frame at rest, in model space, that follows a part or a bone (named by id, else by name; neither: the model's root). A
 * NULL is what the document does not say. */
typedef struct mml_socket {
    const char* id;
    const char* name;
    const char* joint_id;
    const char* joint_name;
    float pos[3];
    float rot_deg[3];
    float scale[3];
} mml_socket;

int32_t mml_socket_count(const mml_model* model);
int32_t mml_socket_get(const mml_model* model, int32_t index, mml_socket* out);
/* A set of them over mml_rig, the caller's (cr_sockets_destroy), which the model must outlive. Of two with one name the first counts;
 * one without a name or whose joint is gone is left out. NULL when it cannot be made. */
cr_sockets* mml_sockets(const mml_model* model);

/* The box round what the faces draw in a pose: `joints` are the rig's skin matrices (cr_rig_pose), 16 floats each. -1 when nothing
 * is drawn, or the pose is of another rig. At rest it is mml_mesh's. */
int32_t mml_posed_box(const mml_model* model, const float* joints, int32_t joint_count, float low[3], float high[3]);

/* Every vertex in such a pose, 3 floats each, for who computes on them. 0, or -1. */
int32_t mml_posed_vertices(const mml_model* model, const float* joints, int32_t joint_count, float* out);

/* The model's own, for as long as it lives. NULL when it has none, or they were taken. */
const cr_rig* mml_rig(const mml_model* model);
const cr_morphs* mml_morphs(const mml_model* model);
const co_mask_plan* mml_groups(const mml_model* model);
/* The same, but the caller's from then on (cr_rig_destroy, cr_morphs_destroy, co_mask_plan_destroy). */
cr_rig* mml_take_rig(mml_model* model);
cr_morphs* mml_take_morphs(mml_model* model);
co_mask_plan* mml_take_groups(mml_model* model);

#ifdef __cplusplus
}
#endif
