/* Mason model editing (med_*, OpenMason #6): the document behind a model editor. One med_model holds
 *
 *   THE MESH      polygons over shared vertices. A face is an ordered loop of vertex ids, and that order is its winding.
 *   THE PARTS     named pieces with a transform, a parent and geometry of their own. Baked together they are the mesh.
 *   THE TEXTURES  which material and which rectangle of its texture each face shows, and the materials.
 *   THE SHADING   which faces are smooth, which edges sharp, and normals of its own (cenda/model_shading.h), part by part.
 *   THE RIG       bones, sockets, weights, shape keys and vertex groups (mason/model_rig.h).
 *   THE DERIVED   the render mesh and the topology of the mesh (cenda/model_mesh.h), kept up to date by every edit.
 *
 * and every operation an editor makes on them. Drawing is the host's (mason/model_draw.h): it uploads the derived mesh
 * and learns from a med_change what an edit left stale. No GL here. Consumed by Java via FFM
 * (com.openmason.engine.modeling).
 *
 * FACE IDS. One face id is one simple polygon: 3 vertices or more, none twice. Ids are stable and never handed out
 * again, because materials and the parts' ranges go by them; deleting a face leaves a gap. Ids are below 2^26. Vertex ids
 * are stable too: a vertex no face uses any more stays.
 *
 * EDITS. An operation with a `change` argument edits the mesh, gives new faces their textures, derives and reports. With
 * change == NULL it is the bare operation on the mesh: textures and derived data are left alone. What it made is in
 * med_results. In a mesh that was baked from parts the edit goes back into them, so that the next bake keeps it: a face
 * belongs to the part of the face it was made of. A part that got more faces moves the ids of the parts behind it, and
 * med_results already has the new ones (MED_BAKED says that ranges moved). An operation that does not apply returns MED_NONE (or 0 where it counts) and has changed nothing.
 *
 * DRAGS. med_move_vertices refreshes the derived mesh in place, at a cost that follows the faces it touches; med_commit
 * ends the drag. Between med_defer_begin and med_defer_end nothing is derived, and the end derives once.
 *
 * PARTS are addressed by their place in the list (0 ..), which only adding, removing, merging and replacing parts
 * change. Any change to them bakes the visible ones into the mesh again. Inside med_parts_hold / med_parts_release a moved
 * part is only noted, and the release bakes once; meanwhile the host draws it through the palette (med_palette_fill).
 *
 * FLOATS are computed in the operation order of the Java editor this replaced, without fused multiply-adds, so that
 * files keep their bytes. Where a list has no natural order (mappings, materials) it comes in java.util.HashMap's, for
 * the same reason.
 *
 * POINTERS a function returns stay valid until the next call that changes the model, strings and results included. THREADS: a
 * model belongs to one thread at a time. ERRORS: MED_ERR_*, with the reason in med_last_error. */
#pragma once

#include <stdint.h>

#include "cenda/model_mesh.h"
#include "cenda/model_shading.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MED_ABI_VERSION 3

enum {
    MED_OK = 0,
    MED_NONE = -1,       /* the operation does not apply; nothing changed. Not an error */
    MED_ERR_ARG = -2,    /* null, a bad count, a loop that is no polygon, inconsistent geometry */
    MED_ERR_RANGE = -3,  /* no such vertex, face, part or material; a face id of 2^26 or more */
    MED_ERR_MEMORY = -4
};

typedef struct med_model med_model;
typedef struct med_snapshot med_snapshot;

/* What an edit left stale. */
enum {
    MED_DERIVED = 1,       /* the render mesh and the topology are new (med_derived hands out another mesh) */
    MED_STRUCTURE = 2,     /* with DERIVED: faces or loops may have changed. Without: only positions and UVs */
    MED_MOVED = 4,         /* the derived mesh was refreshed in place: the corners in `spans` */
    MED_WHOLE = 8,         /* with MOVED: any corner may have moved, and there are no spans */
    MED_UVS = 16,          /* with MOVED: UVs changed too */
    MED_TRIANGLES = 32,    /* triangles differ from before, or their faces do */
    MED_SETTLED = 64,      /* med_commit: a drag ended, and the derived mesh already held it */
    MED_STALE = 128,       /* vertices moved but the derived mesh could not follow; med_commit derives */
    MED_TEXTURES = 256,    /* face mappings changed */
    MED_BAKED = 512,       /* the parts were baked, or took on an edit: their ranges and geometry may be new */
    MED_NORMALS = 1024,    /* corner normals may be other ones: med_corner_normals */
    MED_BONES = 2048,      /* bones or sockets (mason/model_rig.h) */
    MED_WEIGHTS = 4096,    /* weights */
    MED_KEYS = 8192        /* shape keys, vertex groups, or which vertices they are about */
};

#define MED_MAX_SPANS 8

typedef struct med_change {
    int32_t flags;
    int32_t span_count;
    int32_t spans[2 * MED_MAX_SPANS]; /* first corner, count; ascending, apart */
    int64_t bake_ns, import_ns, render_ns, topology_ns, move_ns; /* time spent in each, 0 = did not run */
    int32_t derivations, reserved;
} med_change;

int32_t med_abi_version(void);
const char* med_last_error(void); /* of this thread; "" if none */

/* PARTS_ONLY: baking the parts leaves the mesh alone; the host takes the result from med_baked.
 * EDITS_STAY: edits of the mesh do not reach the parts, and snapshots leave those alone. Only to replay what was recorded when that
 * was so (tests/fixtures/model_edit). */
enum { MED_PARTS_ONLY = 1, MED_EDITS_STAY = 2 };
med_model* med_create(int32_t flags);
void med_destroy(med_model* m);

/* What the last operation made (each says what), as int32. Returns how many. */
int64_t med_results(const med_model* m, const int32_t** out);
/* The same for the functions that produce floats. */
int64_t med_floats(const med_model* m, const float** out);

/* ---- The mesh ------------------------------------------------------------------------------------------------- */

enum {
    MED_POSITIONS = 0,     /* float[3V] */
    MED_FACE_IDS = 1,      /* int32[F], in the order the faces were added */
    MED_LOOP_OFFSETS = 2,  /* int32[F+1]: face f's corners are [offsets[f], offsets[f+1]) */
    MED_LOOP_VERTICES = 3, /* int32[C] */
    MED_LOOP_UVS = 4,      /* float[2C]: authored UVs; 0 for a face without */
    MED_FACE_AUTHORED = 5, /* int32[F]: 1 = the face has authored UVs */
    MED_SOUP_OFFSETS = 6,  /* int32[n+1]: the imported soup vertices behind vertex v, v < n. None (-1) without an import */
    MED_SOUP_VERTICES = 7
};

/* Elements of an array, or -1 when there is none. */
int64_t med_array(med_model* m, int32_t which, const void** out);
/* Faces are numbered below this. */
int32_t med_face_id_bound(const med_model* m);

/* Raw building: nothing is derived, no texture assigned. */
int32_t med_add_vertices(med_model* m, const float* xyz, int32_t count); /* the first new id */
int32_t med_set_positions(med_model* m, const int32_t* vertices, const float* xyz, int32_t count);
/* face < 0 = the next free id. uvs: 2 per corner, or NULL. Returns the id. */
int32_t med_add_face(med_model* m, int32_t face, const int32_t* loop, int32_t count, const float* uvs);
int32_t med_set_loop(med_model* m, int32_t face, const int32_t* loop, int32_t count, const float* uvs);

/* Replaces the mesh by `from`'s, or by the polygons of a triangle soup (co_mesh_import; results = its warnings, three
 * numbers each). Neither derives. */
int32_t med_copy_mesh(med_model* m, const med_model* from);
int32_t med_import(med_model* m, const float* positions, int32_t vertex_count, const float* uvs, int32_t uv_count,
                   const int32_t* indices, int32_t index_count, const int32_t* triangle_faces, int32_t triangle_count);
/* Import and derive, keeping the textures (or dropping them first). */
int32_t med_load(med_model* m, const float* positions, int32_t vertex_count, const float* uvs, int32_t uv_count,
                 const int32_t* indices, int32_t index_count, const int32_t* triangle_faces, int32_t triangle_count,
                 int32_t clear_textures, med_change* change);
/* 1 when positions, faces, loops and authored UVs are the same, bit for bit. */
int32_t med_same_mesh(med_model* a, med_model* b);

/* ---- Operations on the mesh ------------------------------------------------------------------------------------- */

/* A vertex on edge (a, b) at t, in the loop of every face there. Returns it; results = those faces. */
int32_t med_subdivide_edge(med_model* m, int32_t a, int32_t b, float t, med_change* change);
/* The same for the edge between the vertices at e1 and e2 (within 1e-3), where `point` lies along it. */
int32_t med_subdivide_edge_at(med_model* m, const float point[3], const float e1[3], const float e2[3],
                              med_change* change);
/* Joins a and b by an edge across every face that has both, not already neighbours. Returns how many faces it split; results =
 * 4 each: the face (a .. b), the new face (b .. a), where across its texture (float bits), 1 = along u. */
int32_t med_split_faces(med_model* m, int32_t a, int32_t b, med_change* change);
int32_t med_delete_face(med_model* m, int32_t face, med_change* change); /* MED_OK or MED_NONE */
/* A face over these vertices in this order, with `material`. Returns its id, or MED_NONE when they are no polygon. */
int32_t med_create_face(med_model* m, const int32_t* vertices, int32_t count, int32_t material, med_change* change);
/* Every face uses `keep` in place of the others. Edges between them collapse; a face left without area by that goes. Positions
 * stay. Returns how many vertices were merged; results = n, the n rewritten faces, the faces that went. */
int32_t med_merge_vertices(med_model* m, int32_t keep, const int32_t* vertices, int32_t count, med_change* change);
/* What dropping vertices onto others means: each of these merges into the nearest other vertex within 1e-3 that a face uses. */
int32_t med_merge_coincident(med_model* m, const int32_t* vertices, int32_t count, med_change* change);
/* Scales the faces' vertices about a pivot (NULL = their centre by area). Returns how many moved; results = which. */
int32_t med_scale_faces(med_model* m, const int32_t* faces, int32_t count, float factor, const float* pivot,
                        med_change* change);
/* Each face by itself: a smaller one inside it (all borders `amount` wide), or one moved along its normal, joined to its old outline by
 * quads. The face keeps its id on the inner / moved polygon; the quads get its material. Returns how many faces; results = each: the face, n,
 * its n quads, its n new vertices. */
int32_t med_inset_faces(med_model* m, const int32_t* faces, int32_t count, float amount, med_change* change);
int32_t med_extrude_faces(med_model* m, const int32_t* faces, int32_t count, float offset, med_change* change);

/* A drag frame. A vertex given twice takes the last position; ids that do not exist are skipped. */
int32_t med_move_vertices(med_model* m, const int32_t* vertices, const float* xyz, int32_t count, med_change* change);
int32_t med_commit(med_model* m, med_change* change);
/* New positions for the vertices at the first `count` render corners. */
int32_t med_move_corners(med_model* m, const float* xyz, int32_t count, med_change* change);

/* Derives again: after raw building, or a change of textures. */
int32_t med_derive(med_model* m, med_change* change);
void med_defer_begin(med_model* m);
int32_t med_defer_end(med_model* m, med_change* change);

/* ---- The derived mesh ------------------------------------------------------------------------------------------- */

/* The render mesh and topology, or NULL before one. The caller gets a reference (co_mesh_destroy). It stays as it is when a later
 * edit derives another one; moves refresh it in place. */
co_mesh* med_derived(med_model* m);
/* 1 while moves refresh it. */
int32_t med_is_live(const med_model* m);
/* Derives `m`'s mesh with the textures of another model (NULL = none), leaving both alone. */
co_mesh* med_derive_with(med_model* m, const med_model* textures, int32_t stages);

int32_t med_bounds(const med_model* m, float out_min_max[6]); /* MED_NONE for an empty mesh */
/* The outline of each face id: floats = positions; results = the first float of each and the end, then the vertex counts.
 * Returns the face id bound, or MED_NONE. */
int32_t med_face_outlines(med_model* m);
/* The edges face by face: floats = 6 each. Returns how many. */
int32_t med_edge_segments(med_model* m);
/* A face's corners inside its texture rectangle, 0 .. 1: floats = every x, then every y. Returns how many, or MED_NONE. */
int32_t med_face_in_region(med_model* m, int32_t face);
/* The texture each triangle draws with, 0 = the model's own: results. */
int32_t med_triangle_textures(med_model* m);
/* The baked vertex each render corner comes from, seen from the part its face belongs to; -1 = none: results. */
int32_t med_corner_sources(med_model* m);

/* ---- Topology queries on a derived mesh ----------------------------------------------------------------------------- */

/* Each writes up to `capacity` ids and returns how many there are. A walk stops at a border, at an edge with more than two faces and at
 * a face that is no quad. */
int32_t med_edge_loop(const co_mesh* mesh, int32_t edge, int32_t* out, int32_t capacity);
int32_t med_edge_ring(const co_mesh* mesh, int32_t edge, int32_t* out, int32_t capacity);
int32_t med_face_loop(const co_mesh* mesh, int32_t face, int32_t edge, int32_t* out, int32_t capacity);
/* Vertices around a vertex in winding order. */
int32_t med_vertex_ring(const co_mesh* mesh, int32_t vertex, int32_t* out, int32_t capacity);
/* Vertices along the open border through a vertex, from it. */
int32_t med_border_chain(const co_mesh* mesh, int32_t vertex, int32_t* out, int32_t capacity);
/* Island number of each face id; -1 = no neighbours. Returns how many islands. */
int32_t med_face_islands(const co_mesh* mesh, int32_t* out, int32_t capacity);
/* How far a face's furthest corner is from its plane: 0 = flat (every triangle is). Negative for no face. */
float med_face_bend(const co_mesh* mesh, int32_t face);

/* ---- Textures ------------------------------------------------------------------------------------------------------- */

typedef struct med_material {
    int32_t id;
    int32_t texture;
    int32_t layer;    /* the host's */
    int32_t emissive;
    uint32_t tint;
    int32_t has_base; /* base is set */
    float base[4];
    const char* name;
} med_material;

/* flags: CO_MESH_MAPPING_*, one per mapping, or NULL. */
int32_t med_map_faces(med_model* m, const co_face_mapping* mappings, const int32_t* flags, int32_t count);
int32_t med_unmap_face(med_model* m, int32_t face); /* MED_OK or MED_NONE */
/* The whole texture of a material for each face; the default material (0) in place of an unknown one. Returns how many
 * were unknown. */
int32_t med_map_whole(med_model* m, const int32_t* faces, const int32_t* materials, int32_t count);
/* Divides `face`'s rectangle at t between two faces, either of which may be `face`. */
int32_t med_split_mapping(med_model* m, int32_t face, int32_t first, int32_t second, float t, int32_t along_u);
/* Mappings follow their faces to new ids: (old, new) pairs, new < 0 = the face is gone. */
int32_t med_renumber_mappings(med_model* m, const int32_t* pairs, int32_t count);
/* Writes up to `capacity`; returns how many there are. */
int32_t med_mappings(const med_model* m, co_face_mapping* out, int32_t* flags, int32_t capacity);

int32_t med_set_material(med_model* m, const med_material* material);
int32_t med_remove_material(med_model* m, int32_t id); /* MED_NONE for an unknown one and for the default */
int32_t med_material_count(const med_model* m);
int32_t med_material_at(const med_model* m, int32_t index, med_material* out);
/* No mappings, and only the default material. */
void med_clear_textures(med_model* m);

/* A mapped face whose authored UVs are not what projecting it into its rectangle gives keeps them from now on. Returns how
 * many. */
int32_t med_adopt_authored_uvs(med_model* m, float tolerance);
/* Gives the mapped faces of each material rectangles side by side, in proportion to their size. Returns how many faces; stats =
 * shelves, share of the texture used. */
int32_t med_pack_uvs(med_model* m, float out_stats[2]);

/* A polygon's normal, not of unit length; 0 0 0 when it has none. */
int32_t med_polygon_normal(const float* xyz, int32_t count, float out[3]);
/* A polygon flattened and stretched to 0 .. 1 with v down: out = every x, then every y. MED_NONE when it has no area. */
int32_t med_flatten_polygon(const float* xyz, int32_t count, float* out);
/* Its width and height in the same frame. MED_NONE when it has no normal. */
int32_t med_polygon_size(const float* xyz, int32_t count, float out[2]);

/* ---- Shading ---------------------------------------------------------------------------------------------------------- */

/* A mesh is flat until somebody shades it. Shading follows every edit: moved edges stay sharp, and what an edit took away goes.
 * `parts`: places in the list, -1 = the faces of no part; NULL = every one. A part keeps its shading while it is hidden. */
int32_t med_shade_faces(med_model* m, const int32_t* faces, int32_t count, int32_t smooth, med_change* change);
int32_t med_shade_parts(med_model* m, const int32_t* parts, int32_t count, int32_t smooth, med_change* change);
/* Smooth, but not across edges sharper than `degrees` (<= 0: across all). faces NULL = those of the parts. The angle is the parts'. */
int32_t med_shade_auto(med_model* m, const int32_t* parts, int32_t part_count, const int32_t* faces, int32_t face_count, float degrees,
                       med_change* change);
/* Edges by their ends, 6 floats each, as they are in the mesh. */
int32_t med_mark_sharp(med_model* m, const int32_t* parts, int32_t part_count, const float* edges, int32_t edge_count, int32_t sharp,
                       med_change* change);
int32_t med_clear_sharp(med_model* m, const int32_t* parts, int32_t part_count, med_change* change);
/* faces NULL = all of the parts. */
int32_t med_clear_custom_normals(med_model* m, const int32_t* parts, int32_t part_count, const int32_t* faces, int32_t face_count,
                                 med_change* change);
int32_t med_clear_shading(med_model* m, med_change* change);

/* A normal for each render corner: 2 snorm16 (octahedral, as mmd_mesh_normals takes them), -32768 twice at a corner of a flat face.
 * Returns the corners, or MED_NONE when everything is flat. changed (may be NULL): the first corner and how many differ from the last
 * call; everything after a new number of corners. Costs nothing while neither mesh nor shading changed. */
int32_t med_corner_normals(med_model* m, const int16_t** out, int32_t changed[2]);

typedef struct med_shading_info {
    int32_t part; /* -1: the faces of no part; -2: of a part that is gone */
    int32_t faces, smooth_faces, sharp_edges, custom_normals;
    float auto_smooth; /* degrees, 0 = off */
    const char* key;   /* the part's id, "" for no part */
} med_shading_info;
/* Of every part that has faces or shading. Writes up to `capacity`, returns how many. */
int32_t med_shading_summary(med_model* m, med_shading_info* out, int32_t capacity);
/* What a part keeps (-1: the faces of no part), to look at with co_shading_*; NULL when all of it is flat. */
const co_shading* med_part_shading(const med_model* m, int32_t part);

/* From a document with mesh, parts and shading, whose parts the model has already (by id). One without parts: all is `fallback`'s. */
int32_t med_shading_load(med_model* m, const co_doc* doc, int32_t fallback, med_change* change);
/* Into a document that has the mesh and the parts as they are written. */
int32_t med_shading_save(med_model* m, co_doc* doc);

/* ---- Parts ----------------------------------------------------------------------------------------------------------- */

typedef struct med_geometry {
    const float* positions;       /* 3 a vertex */
    const float* uvs;             /* 2 a vertex, or NULL */
    const int32_t* indices;
    const int32_t* triangle_faces; /* the part's own face ids, from 0; or NULL */
    int32_t vertex_count, index_count, triangle_count;
    int32_t face_count;           /* ids the part takes up in the model */
} med_geometry;

typedef struct med_part {
    const char* id;
    const char* name;   /* may be NULL */
    const char* parent; /* another part, or something of the host's (a bone); NULL = none */
    const char* bone;
    float origin[3], position[3], rotation[3], scale[3]; /* rotation: XYZ degrees about the origin */
    int32_t visible, locked;
    int32_t has_range;
    int32_t vertex_start, vertex_count, index_start, index_count, face_start, face_count; /* in the baked mesh */
    int64_t geometry_revision;
} med_part;

/* Matrices are 16 floats, column by column, with JOML's property bits (which decide how it multiplies and inverts them). */

/* World matrix of a parent that is neither a part nor a bone of the model. Returns its property bits, or a negative number for none. It may ask for
 * the matrices of parts the thing itself hangs from, and must not change the model. */
typedef int32_t (*med_parent_fn)(void* user, const char* id, float out[16]);
void med_set_parents(med_model* m, med_parent_fn parents, void* user);

int32_t med_part_count(const med_model* m);
int32_t med_part_at(const med_model* m, int32_t part, med_part* out);
int32_t med_part_geometry(const med_model* m, int32_t part, med_geometry* out);

/* Each returns the part's place. `part`'s range is ignored. name NULL or blank = "Part <n>". */
int32_t med_part_add(med_model* m, const med_part* part, const med_geometry* geometry, med_change* change);
int32_t med_part_duplicate(med_model* m, int32_t part, const char* new_id, med_change* change);
int32_t med_parts_merge(med_model* m, const int32_t* parts, int32_t count, const char* new_id, const char* name,
                        med_change* change);
/* All parts at once, and the name counter starts again. */
int32_t med_parts_replace(med_model* m, const med_part* parts, const med_geometry* geometry, int32_t count,
                          med_change* change);
/* Its children go to its parent. */
int32_t med_part_remove(med_model* m, int32_t part, med_change* change);

int32_t med_part_rename(med_model* m, int32_t part, const char* name);
int32_t med_part_lock(med_model* m, int32_t part, int32_t locked);
int32_t med_part_show(med_model* m, int32_t part, int32_t visible, med_change* change);
/* MED_NONE when it already is there, or would be its own ancestor. */
int32_t med_part_attach(med_model* m, int32_t part, const char* parent, med_change* change);
/* Origin, position, rotation, scale of each. Locked and unchanged ones are skipped. Returns how many moved; results = which. */
int32_t med_parts_transform(med_model* m, const int32_t* parts, const float* transforms, int32_t count,
                            med_change* change);
int32_t med_part_set_geometry(med_model* m, int32_t part, const med_geometry* geometry, med_change* change);
/* Moves a vertex and those at the same place. Returns how many. */
int32_t med_part_move_vertex(med_model* m, int32_t part, int32_t vertex, const float xyz[3], med_change* change);
/* Takes moved render corners back into the geometry of the parts they come from. Bakes nothing. */
int32_t med_parts_take_corners(med_model* m, const int32_t* corners, const float* xyz, int32_t count);
/* The same for vertices of the mesh, where they are now: the end of a drag. One that has not moved stays exact. */
int32_t med_parts_take_vertices(med_model* m, const int32_t* vertices, int32_t count);

/* The last vertices of a part's geometry, which edits of the mesh added since it was given: each lies on the way from a to b (t: how
 * far), two vertices before it. For what a host keeps by vertex, such as weights. Returns how many. */
typedef struct med_grown {
    int32_t a, b;
    float t;
} med_grown;
int32_t med_part_grown(const med_model* m, int32_t part, const med_grown** out);

/* World matrix of a part, and the one its vertices are baked with (MED_NONE while hidden). Return property bits. */
int32_t med_part_world(med_model* m, int32_t part, float out[16]);
int32_t med_part_baked(const med_model* m, int32_t part, float out[16]);

void med_parts_hold(med_model* m);
/* 1 when this bakes: the outermost release after something moved. */
int32_t med_parts_release(med_model* m, med_change* change);
/* Depth of holds, 1 = something waits for the bake, bakes so far. */
void med_parts_state(const med_model* m, int32_t* holds, int32_t* pending, int64_t* bakes);
/* Something of the host's that parts hang from moved. POSED: only for display, so nothing is baked. */
enum { MED_POSED = 1 };
int32_t med_parents_moved(med_model* m, int32_t flags, med_change* change);
int32_t med_parts_bake(med_model* m, med_change* change);
/* Bakes when a part is no longer where it was baked: 1, else 0. */
int32_t med_parts_bake_if_moved(med_model* m, med_change* change);

/* The last bake: combined geometry with model-wide face ids. results = the (old, new) face ids it moved, new < 0 = gone. */
int32_t med_baked(med_model* m, med_geometry* out);

/* ---- Drawing parts where they are, not where they were baked --------------------------------------------------------- */

/* A skin over a part's vertices: per vertex (first record, records); a record is a joint and a unorm16 weight. Joint 65535 = the part. */
typedef struct med_part_skin {
    const int32_t* ranges; /* NULL = none */
    const uint16_t* influences;
    int32_t vertex_count, reserved;
} med_part_skin;

typedef struct med_binding {
    const int32_t* ranges;      /* per render corner, in the same form; joints are palette slots */
    const uint16_t* influences;
    int32_t corner_count, influence_count, slot_count, reserved;
} med_binding;

/* Binds each render corner to its part's slot, or to one slot per joint and part of a skin. skins: one a part, or NULL. */
int32_t med_palette_bind(med_model* m, const med_part_skin* skins, int32_t count, med_binding* out);

typedef struct med_pose {
    const float* joint_skin;           /* 16 a joint: rest -> posed */
    const int32_t* joint_properties;   /* negative = no such joint */
    const float* part_rest;            /* 16 a part: its world matrix at rest */
    const int32_t* part_properties;    /* negative = where the part is now */
    int32_t joint_count, part_count;
} med_pose;

/* Writes the slots' matrices: `base` where a part is as baked, else base * world * baked^-1. Returns 1 when any differs from base. */
int32_t med_palette_fill(med_model* m, const float base[16], int32_t base_properties, const med_pose* pose, float* out,
                         int32_t capacity);

/* ---- Snapshots -------------------------------------------------------------------------------------------------------- */

/* The mesh, its textures, its shading, the parts and the rig. A snapshot shares what did not change with the model and with other snapshots. */
med_snapshot* med_capture(med_model* m);
void med_snapshot_destroy(med_snapshot* s);
/* since NULL: back to `s`. Else `since` is what somebody went to from `s` (the other end of an undo step), and of the parts only what
 * differs between the two goes back: a part that was moved or added afterwards, without an undo step, stays so. The rig always goes back whole. */
int32_t med_restore(med_model* m, const med_snapshot* s, const med_snapshot* since, med_change* change);
int32_t med_same_snapshot(const med_snapshot* a, const med_snapshot* b);

/* ---- Shapes ------------------------------------------------------------------------------------------------------------ */

enum {
    MED_CUBE, MED_PYRAMID, MED_PANE, MED_SPRITE, MED_CYLINDER, MED_CONE, MED_SPHERE, MED_HEMISPHERE, MED_WEDGE, MED_TORUS,
    MED_CROSS, MED_SHAPE_COUNT
};
/* A primitive of this size, its front towards -Z, every face wound outward. Valid until the next call on this thread. */
int32_t med_shape(int32_t shape, const float size[3], med_geometry* out);

/* ---- Winding ---------------------------------------------------------------------------------------------------------- */

enum { MED_OUTWARD = 0, MED_INWARD = 1, MED_UNKNOWN = 2 };
enum { MED_BY_NOTHING = 0, MED_BY_PARITY = 1, MED_BY_CENTROID = 2, MED_BY_BOX = 3 };
/* Why the mesh as a whole has no inside. TOO_LARGE is only too much to be sure. */
enum { MED_SOLID = 0, MED_NO_FACES, MED_NON_MANIFOLD, MED_OPEN, MED_NO_VOLUME, MED_TOO_LARGE };

typedef struct med_face_winding {
    int32_t face, orientation, method;
    int32_t degenerate, non_planar;
    float normal[3], area;
} med_face_winding;

typedef struct med_winding {
    int32_t closed, reason;
    float volume;
    int32_t face_count;
    const med_face_winding* faces; /* by face id */
} med_winding;

/* Which way each face of the mesh points. */
int32_t med_analyze_winding(med_model* m, med_winding* out);

#ifdef __cplusplus
}
#endif
