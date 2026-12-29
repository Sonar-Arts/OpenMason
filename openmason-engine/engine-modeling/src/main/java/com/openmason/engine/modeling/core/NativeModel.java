package com.openmason.engine.modeling.core;

import com.openmason.engine.cenda.NativeApi;
import com.openmason.engine.format.omo.OMOFormat;
import com.openmason.engine.format.omo.OmoDocument;
import com.openmason.engine.modeling.editable.CendaMesh;
import com.openmason.engine.modeling.parts.MeshRange;
import com.openmason.engine.modeling.parts.ModelPartDescriptor;
import com.openmason.engine.modeling.parts.PartMeshRebuilder.PartGeometry;
import com.openmason.engine.modeling.parts.PartTransform;
import com.openmason.engine.modeling.uv.FaceTextureMapping;
import com.openmason.engine.modeling.uv.MaterialDefinition;
import com.openmason.engine.rig.PackedSkin;
import org.joml.Matrix4f;
import org.joml.Vector3f;
import org.joml.Vector3fc;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.lang.foreign.AddressLayout;
import java.lang.foreign.Arena;
import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.Linker;
import java.lang.foreign.MemoryLayout;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.lang.invoke.MethodHandle;
import java.lang.invoke.MethodHandles;
import java.lang.invoke.MethodType;
import java.lang.ref.Cleaner;
import java.lang.ref.WeakReference;
import java.util.ArrayList;
import java.util.Collection;
import java.util.List;
import java.util.Map;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.atomic.AtomicLong;
import java.util.function.Consumer;
import java.util.function.Function;

/**
 * The FFM binding of the native model document ({@code mason/model_edit.h}, {@code med_*}): mesh, textures, parts and what
 * is derived from them, with every edit. It only marshals. The classes hosts use are views of it:
 * {@link com.openmason.engine.modeling.editable.EditableMesh EditableMesh},
 * {@link com.openmason.engine.modeling.uv.FaceTextureManager FaceTextureManager},
 * {@link com.openmason.engine.modeling.parts.ModelPartManager ModelPartManager}; an
 * {@link com.openmason.engine.modeling.EditableModel EditableModel} has one document behind all three. There is no Java
 * fallback.
 *
 * <p>Views keep copies of what they read and compare an epoch to know when those are old. An edit's {@link Change} goes to
 * the {@linkplain #onChange listener} before the edit returns. A model belongs to one thread at a time.
 */
public final class NativeModel {

    private static final Logger logger = LoggerFactory.getLogger(NativeModel.class);

    /** Must equal {@code MED_ABI_VERSION} in model_edit.h (build-kernels.sh greps this spelling). */
    static final int EXPECTED_ABI = 3;

    /** What an operation that does not apply returns. */
    public static final int NONE = -1;

    /** {@link Change#flags}. */
    public static final int DERIVED = 1, STRUCTURE = 2, MOVED = 4, WHOLE = 8, UVS = 16, TRIANGLES = 32, SETTLED = 64,
        STALE = 128, TEXTURES = 256, BAKED = 512, NORMALS = 1024;

    /** {@link #ints} / {@link #floats}. */
    public static final int POSITIONS = 0, FACE_IDS = 1, LOOP_OFFSETS = 2, LOOP_VERTICES = 3, LOOP_UVS = 4, FACE_AUTHORED = 5,
        SOUP_OFFSETS = 6, SOUP_VERTICES = 7;

    private static final int ERR_MEMORY = -4;
    private static final int PARTS_ONLY = 1, EDITS_STAY = 2, POSED = 1;
    private static final long CHANGE_BYTES = 120, MAPPING_BYTES = 32, MATERIAL_BYTES = 48, GEOMETRY_BYTES = 48,
        PART_BYTES = 128, PLACEMENT_FLOATS = 12, SHADING_INFO_BYTES = 32;

    private static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    private static final ValueLayout.OfLong I64 = ValueLayout.JAVA_LONG;
    private static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;
    private static final ValueLayout.OfShort I16 = ValueLayout.JAVA_SHORT;
    private static final AddressLayout ADDR = ValueLayout.ADDRESS;
    private static final MemorySegment NULL = MemorySegment.NULL;

    private static final NativeApi API = NativeApi.open("Mason model editing", "med_abi_version", EXPECTED_ABI);

    private static MethodHandle returning(MemoryLayout result, String name, MemoryLayout... arguments) {
        return API.function(name, FunctionDescriptor.of(result, arguments));
    }

    /** A function of the model that returns a count or a code. */
    private static MethodHandle on(String name, MemoryLayout... arguments) {
        MemoryLayout[] all = new MemoryLayout[arguments.length + 1];
        all[0] = ADDR;
        System.arraycopy(arguments, 0, all, 1, arguments.length);
        return returning(I32, name, all);
    }

    private static final MethodHandle LAST_ERROR = returning(ADDR, "med_last_error");
    private static final MethodHandle CREATE = returning(ADDR, "med_create", I32);
    private static final MethodHandle DESTROY = API.function("med_destroy", FunctionDescriptor.ofVoid(ADDR));
    private static final MethodHandle RESULTS = returning(I64, "med_results", ADDR, ADDR);
    private static final MethodHandle FLOATS = returning(I64, "med_floats", ADDR, ADDR);
    private static final MethodHandle ARRAY = returning(I64, "med_array", ADDR, I32, ADDR);
    private static final MethodHandle FACE_ID_BOUND = on("med_face_id_bound");
    private static final MethodHandle ADD_VERTICES = on("med_add_vertices", ADDR, I32);
    private static final MethodHandle SET_POSITIONS = on("med_set_positions", ADDR, ADDR, I32);
    private static final MethodHandle ADD_FACE = on("med_add_face", I32, ADDR, I32, ADDR);
    private static final MethodHandle SET_LOOP = on("med_set_loop", I32, ADDR, I32, ADDR);
    private static final MethodHandle COPY_MESH = on("med_copy_mesh", ADDR);
    private static final MethodHandle IMPORT = on("med_import", ADDR, I32, ADDR, I32, ADDR, I32, ADDR, I32);
    private static final MethodHandle LOAD = on("med_load", ADDR, I32, ADDR, I32, ADDR, I32, ADDR, I32, I32, ADDR);
    private static final MethodHandle SAME_MESH = on("med_same_mesh", ADDR);
    private static final MethodHandle SUBDIVIDE = on("med_subdivide_edge", I32, I32, F32, ADDR);
    private static final MethodHandle SUBDIVIDE_AT = on("med_subdivide_edge_at", ADDR, ADDR, ADDR, ADDR);
    private static final MethodHandle SPLIT_FACES = on("med_split_faces", I32, I32, ADDR);
    private static final MethodHandle DELETE_FACE = on("med_delete_face", I32, ADDR);
    private static final MethodHandle CREATE_FACE = on("med_create_face", ADDR, I32, I32, ADDR);
    private static final MethodHandle MERGE = on("med_merge_vertices", I32, ADDR, I32, ADDR);
    private static final MethodHandle MERGE_COINCIDENT = on("med_merge_coincident", ADDR, I32, ADDR);
    private static final MethodHandle SCALE_FACES = on("med_scale_faces", ADDR, I32, F32, ADDR, ADDR);
    private static final MethodHandle INSET = on("med_inset_faces", ADDR, I32, F32, ADDR);
    private static final MethodHandle EXTRUDE = on("med_extrude_faces", ADDR, I32, F32, ADDR);
    private static final MethodHandle MOVE = on("med_move_vertices", ADDR, ADDR, I32, ADDR);
    private static final MethodHandle COMMIT = on("med_commit", ADDR);
    private static final MethodHandle MOVE_CORNERS = on("med_move_corners", ADDR, I32, ADDR);
    private static final MethodHandle DERIVE = on("med_derive", ADDR);
    private static final MethodHandle DEFER_BEGIN = API.function("med_defer_begin", FunctionDescriptor.ofVoid(ADDR));
    private static final MethodHandle DEFER_END = on("med_defer_end", ADDR);
    private static final MethodHandle DERIVED_MESH = returning(ADDR, "med_derived", ADDR);
    private static final MethodHandle IS_LIVE = on("med_is_live");
    private static final MethodHandle DERIVE_WITH = returning(ADDR, "med_derive_with", ADDR, ADDR, I32);
    private static final MethodHandle BOUNDS = on("med_bounds", ADDR);
    private static final MethodHandle FACE_OUTLINES = on("med_face_outlines");
    private static final MethodHandle EDGE_SEGMENTS = on("med_edge_segments");
    private static final MethodHandle FACE_IN_REGION = on("med_face_in_region", I32);
    private static final MethodHandle TRIANGLE_TEXTURES = on("med_triangle_textures");
    private static final MethodHandle CORNER_SOURCES = on("med_corner_sources");
    private static final MethodHandle MAP_FACES = on("med_map_faces", ADDR, ADDR, I32);
    private static final MethodHandle UNMAP_FACE = on("med_unmap_face", I32);
    private static final MethodHandle MAP_WHOLE = on("med_map_whole", ADDR, ADDR, I32);
    private static final MethodHandle SPLIT_MAPPING = on("med_split_mapping", I32, I32, I32, F32, I32);
    private static final MethodHandle RENUMBER = on("med_renumber_mappings", ADDR, I32);
    private static final MethodHandle MAPPINGS = on("med_mappings", ADDR, ADDR, I32);
    private static final MethodHandle SET_MATERIAL = on("med_set_material", ADDR);
    private static final MethodHandle REMOVE_MATERIAL = on("med_remove_material", I32);
    private static final MethodHandle MATERIAL_COUNT = on("med_material_count");
    private static final MethodHandle MATERIAL_AT = on("med_material_at", I32, ADDR);
    private static final MethodHandle CLEAR_TEXTURES = API.function("med_clear_textures", FunctionDescriptor.ofVoid(ADDR));
    private static final MethodHandle ADOPT_UVS = on("med_adopt_authored_uvs", F32);
    private static final MethodHandle PACK_UVS = on("med_pack_uvs", ADDR);
    private static final MethodHandle POLYGON_NORMAL = returning(I32, "med_polygon_normal", ADDR, I32, ADDR);
    private static final MethodHandle FLATTEN = returning(I32, "med_flatten_polygon", ADDR, I32, ADDR);
    private static final MethodHandle POLYGON_SIZE = returning(I32, "med_polygon_size", ADDR, I32, ADDR);
    private static final MethodHandle SET_PARENTS = API.function("med_set_parents", FunctionDescriptor.ofVoid(ADDR, ADDR, ADDR));
    private static final MethodHandle PART_COUNT = on("med_part_count");
    private static final MethodHandle PART_AT = on("med_part_at", I32, ADDR);
    private static final MethodHandle PART_GEOMETRY = on("med_part_geometry", I32, ADDR);
    private static final MethodHandle PART_ADD = on("med_part_add", ADDR, ADDR, ADDR);
    private static final MethodHandle PART_DUPLICATE = on("med_part_duplicate", I32, ADDR, ADDR);
    private static final MethodHandle PARTS_MERGE = on("med_parts_merge", ADDR, I32, ADDR, ADDR, ADDR);
    private static final MethodHandle PARTS_REPLACE = on("med_parts_replace", ADDR, ADDR, I32, ADDR);
    private static final MethodHandle PART_REMOVE = on("med_part_remove", I32, ADDR);
    private static final MethodHandle PART_RENAME = on("med_part_rename", I32, ADDR);
    private static final MethodHandle PART_LOCK = on("med_part_lock", I32, I32);
    private static final MethodHandle PART_SHOW = on("med_part_show", I32, I32, ADDR);
    private static final MethodHandle PART_ATTACH = on("med_part_attach", I32, ADDR, ADDR);
    private static final MethodHandle PARTS_TRANSFORM = on("med_parts_transform", ADDR, ADDR, I32, ADDR);
    private static final MethodHandle PART_SET_GEOMETRY = on("med_part_set_geometry", I32, ADDR, ADDR);
    private static final MethodHandle PART_MOVE_VERTEX = on("med_part_move_vertex", I32, I32, ADDR, ADDR);
    private static final MethodHandle TAKE_CORNERS = on("med_parts_take_corners", ADDR, ADDR, I32);
    private static final MethodHandle PART_WORLD = on("med_part_world", I32, ADDR);
    private static final MethodHandle PART_BAKED = on("med_part_baked", I32, ADDR);
    private static final MethodHandle PARTS_HOLD = API.function("med_parts_hold", FunctionDescriptor.ofVoid(ADDR));
    private static final MethodHandle PARTS_RELEASE = on("med_parts_release", ADDR);
    private static final MethodHandle PARTS_STATE = API.function("med_parts_state",
        FunctionDescriptor.ofVoid(ADDR, ADDR, ADDR, ADDR));
    private static final MethodHandle PARENTS_MOVED = on("med_parents_moved", I32, ADDR);
    private static final MethodHandle PARTS_BAKE = on("med_parts_bake", ADDR);
    private static final MethodHandle BAKE_IF_MOVED = on("med_parts_bake_if_moved", ADDR);
    private static final MethodHandle LAST_BAKE = on("med_baked", ADDR);
    private static final MethodHandle PALETTE_BIND = on("med_palette_bind", ADDR, I32, ADDR);
    private static final MethodHandle PALETTE_FILL = on("med_palette_fill", ADDR, I32, ADDR, ADDR, I32);
    private static final MethodHandle CAPTURE = returning(ADDR, "med_capture", ADDR);
    private static final MethodHandle SNAPSHOT_DESTROY = API.function("med_snapshot_destroy", FunctionDescriptor.ofVoid(ADDR));
    private static final MethodHandle RESTORE = on("med_restore", ADDR, ADDR, ADDR);
    private static final MethodHandle SAME_SNAPSHOT = returning(I32, "med_same_snapshot", ADDR, ADDR);
    private static final MethodHandle SHAPE = returning(I32, "med_shape", I32, ADDR, ADDR);
    private static final MethodHandle WINDING = on("med_analyze_winding", ADDR);
    private static final MethodHandle SHADE_FACES = on("med_shade_faces", ADDR, I32, I32, ADDR);
    private static final MethodHandle SHADE_PARTS = on("med_shade_parts", ADDR, I32, I32, ADDR);
    private static final MethodHandle SHADE_AUTO = on("med_shade_auto", ADDR, I32, ADDR, I32, F32, ADDR);
    private static final MethodHandle MARK_SHARP = on("med_mark_sharp", ADDR, I32, ADDR, I32, I32, ADDR);
    private static final MethodHandle CLEAR_SHARP = on("med_clear_sharp", ADDR, I32, ADDR);
    private static final MethodHandle CLEAR_CUSTOM_NORMALS = on("med_clear_custom_normals", ADDR, I32, ADDR, I32, ADDR);
    private static final MethodHandle CLEAR_SHADING = on("med_clear_shading", ADDR);
    private static final MethodHandle CORNER_NORMALS = returning(I32, "med_corner_normals", ADDR, ADDR, ADDR);
    private static final MethodHandle SHADING_SUMMARY = returning(I32, "med_shading_summary", ADDR, ADDR, I32);
    private static final MethodHandle PART_SHADING = returning(ADDR, "med_part_shading", ADDR, I32);
    private static final MethodHandle SHADING_LOAD = on("med_shading_load", ADDR, I32, ADDR);
    private static final MethodHandle SHADING_SAVE = on("med_shading_save", ADDR);

    private static final Cleaner CLEANER = Cleaner.create();

    /** Frees a native object with the Java one. */
    private record Destroy(MethodHandle destructor, MemorySegment object, Runnable also) implements Runnable {
        @Override
        public void run() {
            try {
                destructor.invokeExact(object);
            } catch (Throwable t) {
                throw NativeApi.rethrow(t);
            }
            also.run();
        }
    }

    // ── What an edit left stale ────────────────────────────────────────────────

    /**
     * {@code med_change}.
     *
     * @param spans first corner, count: pairs
     */
    public record Change(int flags, int[] spans, long bakeNanos, long importNanos, long renderNanos, long topologyNanos,
                         long moveNanos) {

        public boolean has(int flag) {
            return (flags & flag) != 0;
        }

        private static Change read(MemorySegment c) {
            int[] spans = new int[c.get(I32, 4) * 2];
            for (int i = 0; i < spans.length; i++) spans[i] = c.get(I32, 8 + 4L * i);
            return new Change(c.get(I32, 0), spans, c.get(I64, 72), c.get(I64, 80), c.get(I64, 88), c.get(I64, 96),
                c.get(I64, 104));
        }
    }

    private static final Consumer<Change> NOBODY = change -> { };

    private final MemorySegment model;
    private Consumer<Change> listener = NOBODY;
    private int[] results = {};
    private short[] normals;
    private boolean normalsPendingFull;
    private int pendingNormalFirst, pendingNormalCount;
    private long positionsEpoch, facesEpoch, texturesEpoch, partsEpoch;

    /** @param partsOnly baking the parts leaves the mesh alone, and the host takes {@link #lastBake()} */
    public NativeModel(boolean partsOnly) {
        this(partsOnly ? PARTS_ONLY : 0);
    }

    /** A model whose parts never learn of edits of the mesh, as it was before OpenMason #194: only to replay recorded edits. */
    public static NativeModel whoseEditsStay() {
        return new NativeModel(EDITS_STAY);
    }

    private NativeModel(int flags) {
        API.require();
        try {
            model = (MemorySegment) CREATE.invokeExact(flags);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
        if (model.equals(NULL)) throw new OutOfMemoryError("model");
        long number = key;
        CLEANER.register(this, new Destroy(DESTROY, model, () -> PARENTS.remove(number)));
    }

    public static boolean isAvailable() {
        return API.available();
    }

    /** Called with each edit that left something stale. */
    public void onChange(Consumer<Change> listener) {
        this.listener = listener != null ? listener : NOBODY;
    }

    /** Changes when a vertex may have moved. */
    public long positionsEpoch() {
        return positionsEpoch;
    }

    /** Changes when faces, loops, authored UVs or the soup mapping may have. */
    public long facesEpoch() {
        return facesEpoch;
    }

    public long texturesEpoch() {
        return texturesEpoch;
    }

    public long partsEpoch() {
        return partsEpoch;
    }

    /** What the last operation made; each says what. */
    public int[] results() {
        return results;
    }

    // ── Calling ────────────────────────────────────────────────────────────────

    @FunctionalInterface
    private interface Call {
        int run(Arena arena, MemorySegment change) throws Throwable;
    }

    /** An edit with everything it may touch: results are read and the change is told before it returns. */
    private int edit(Call call) {
        partsEpoch++; // before too: a parent resolver may look at the parts while the edit runs
        int code;
        Change change;
        int[] made;
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment c = arena.allocate(CHANGE_BYTES, 8);
            code = check(call.run(arena, c));
            change = Change.read(c);
            made = borrowInts(RESULTS);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        } finally {
            changed();
        }
        if (change.flags() != 0) listener.accept(change);
        results = made; // the listener may have asked for something
        return code;
    }

    private void changed() {
        positionsEpoch++;
        facesEpoch++;
        texturesEpoch++;
        partsEpoch++;
    }

    /** A call that reads, or that changes only what the caller's epoch covers. */
    private int plain(Call call) {
        try (Arena arena = Arena.ofConfined()) {
            return check(call.run(arena, NULL));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    private static int check(int code) throws Throwable {
        if (code >= NONE) return code;
        String why = lastError();
        if (code == ERR_MEMORY) throw new OutOfMemoryError(why);
        throw new IllegalArgumentException(why);
    }

    private static String lastError() throws Throwable {
        return NativeApi.text((MemorySegment) LAST_ERROR.invokeExact());
    }

    private int[] borrowInts(MethodHandle getter) throws Throwable {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment out = arena.allocate(ADDR);
            long n = (long) getter.invokeExact(model, out);
            return n <= 0 ? new int[0] : out.get(ADDR, 0).reinterpret(n * 4).toArray(I32);
        }
    }

    private float[] borrowFloats() throws Throwable {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment out = arena.allocate(ADDR);
            long n = (long) FLOATS.invokeExact(model, out);
            return n <= 0 ? new float[0] : out.get(ADDR, 0).reinterpret(n * 4).toArray(F32);
        }
    }

    private static MemorySegment of(Arena arena, int[] a) {
        return a == null ? NULL : arena.allocateFrom(I32, a);
    }

    private static MemorySegment of(Arena arena, float[] a) {
        return a == null ? NULL : arena.allocateFrom(F32, a);
    }

    private static MemorySegment of(Arena arena, String s) {
        return s == null ? NULL : arena.allocateFrom(s);
    }

    private static MemorySegment of(Arena arena, Vector3fc v) {
        return v == null ? NULL : arena.allocateFrom(F32, v.x(), v.y(), v.z());
    }

    private static int count(int[] a) {
        return a == null ? 0 : a.length;
    }

    private static int count(float[] a, int each) {
        return a == null ? 0 : a.length / each;
    }

    private static int[] ints(MemorySegment at, int count) {
        return at.equals(NULL) ? null : count == 0 ? new int[0] : at.reinterpret(4L * count).toArray(I32);
    }

    private static float[] floats(MemorySegment at, int count) {
        return at.equals(NULL) ? null : count == 0 ? new float[0] : at.reinterpret(4L * count).toArray(F32);
    }

    // ── The mesh ───────────────────────────────────────────────────────────────

    private MemorySegment array(int which) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment out = arena.allocate(ADDR);
            long n = (long) ARRAY.invokeExact(model, which, out);
            return n < 0 ? null : n == 0 ? NULL : out.get(ADDR, 0).reinterpret(n * 4);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** A copy of an array of the mesh, or null when there is none. */
    public int[] ints(int which) {
        MemorySegment a = array(which);
        return a == null ? null : a.toArray(I32);
    }

    /** {@link #ints} for {@link #POSITIONS} and {@link #LOOP_UVS}. */
    public float[] floats(int which) {
        MemorySegment a = array(which);
        return a == null ? null : a.toArray(F32);
    }

    public int faceIdBound() {
        return plain((arena, none) -> (int) FACE_ID_BOUND.invokeExact(model));
    }

    /** @return the first new vertex */
    public int addVertices(float... xyz) {
        facesEpoch++;
        positionsEpoch++;
        return plain((arena, none) -> (int) ADD_VERTICES.invokeExact(model, of(arena, xyz), count(xyz, 3)));
    }

    public void setPositions(int[] vertices, float[] xyz) {
        positionsEpoch++;
        plain((arena, none) -> (int) SET_POSITIONS.invokeExact(model, of(arena, vertices), of(arena, xyz), count(vertices)));
    }

    /** @param face negative = the next free id */
    public int addFace(int face, int[] loop, float[] uvs) {
        facesEpoch++;
        return plain((arena, none) -> (int) ADD_FACE.invokeExact(model, face, of(arena, loop), count(loop), of(arena, uvs)));
    }

    public void setLoop(int face, int[] loop, float[] uvs) {
        facesEpoch++;
        plain((arena, none) -> (int) SET_LOOP.invokeExact(model, face, of(arena, loop), count(loop), of(arena, uvs)));
    }

    public void copyMesh(NativeModel from) {
        plain((arena, none) -> (int) COPY_MESH.invokeExact(model, from.model));
        changed();
    }

    /** {@code med_import}; the {@link #results} are its warnings. */
    public void importSoup(float[] positions, float[] uvs, int[] indices, int[] triangleFaces) {
        edit((arena, change) -> (int) IMPORT.invokeExact(model, of(arena, positions), count(positions, 3), of(arena, uvs),
            count(uvs, 1), of(arena, indices), count(indices), of(arena, triangleFaces), count(triangleFaces)));
    }

    public void load(float[] positions, float[] uvs, int[] indices, int[] triangleFaces, boolean clearTextures) {
        edit((arena, change) -> (int) LOAD.invokeExact(model, of(arena, positions), count(positions, 3), of(arena, uvs),
            count(uvs, 1), of(arena, indices), count(indices), of(arena, triangleFaces), count(triangleFaces),
            clearTextures ? 1 : 0, change));
    }

    public boolean sameMesh(NativeModel other) {
        return plain((arena, none) -> (int) SAME_MESH.invokeExact(model, other.model)) == 1;
    }

    // ── Operations ─────────────────────────────────────────────────────────────

    /** With {@code whole} the model follows (textures, derived mesh); without, only the mesh changes. */
    private int operate(boolean whole, Call call) {
        return edit((arena, change) -> call.run(arena, whole ? change : NULL));
    }

    public int subdivideEdge(int a, int b, float t, boolean whole) {
        return operate(whole, (arena, change) -> (int) SUBDIVIDE.invokeExact(model, a, b, t, change));
    }

    public int subdivideEdgeAt(Vector3f point, Vector3f end1, Vector3f end2) {
        return operate(true, (arena, change) -> (int) SUBDIVIDE_AT.invokeExact(model, of(arena, point), of(arena, end1),
            of(arena, end2), change));
    }

    public int splitFaces(int a, int b, boolean whole) {
        return operate(whole, (arena, change) -> (int) SPLIT_FACES.invokeExact(model, a, b, change));
    }

    public boolean deleteFace(int face, boolean whole) {
        return operate(whole, (arena, change) -> (int) DELETE_FACE.invokeExact(model, face, change)) != NONE;
    }

    public int createFace(int[] vertices, int material, boolean whole) {
        return operate(whole, (arena, change) -> (int) CREATE_FACE.invokeExact(model, of(arena, vertices), count(vertices),
            material, change));
    }

    public int mergeVertices(int keep, int[] others, boolean whole) {
        return operate(whole, (arena, change) -> (int) MERGE.invokeExact(model, keep, of(arena, others), count(others), change));
    }

    public int mergeCoincident(int[] dropped) {
        return operate(true, (arena, change) -> (int) MERGE_COINCIDENT.invokeExact(model, of(arena, dropped), count(dropped),
            change));
    }

    public int scaleFaces(int[] faces, float factor, Vector3f pivot, boolean whole) {
        return operate(whole, (arena, change) -> (int) SCALE_FACES.invokeExact(model, of(arena, faces), count(faces), factor,
            of(arena, pivot), change));
    }

    public int insetFaces(int[] faces, float amount, boolean whole) {
        return operate(whole, (arena, change) -> (int) INSET.invokeExact(model, of(arena, faces), count(faces), amount, change));
    }

    public int extrudeFaces(int[] faces, float offset, boolean whole) {
        return operate(whole, (arena, change) -> (int) EXTRUDE.invokeExact(model, of(arena, faces), count(faces), offset,
            change));
    }

    /** A drag frame: only positions change, and the change is returned, not told. */
    public Change moveVertices(int[] vertices, float[] xyz, int count) {
        positionsEpoch++;
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment c = arena.allocate(CHANGE_BYTES, 8);
            check((int) MOVE.invokeExact(model, of(arena, vertices), of(arena, xyz), count, c));
            return Change.read(c);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    public void commit() {
        edit((arena, change) -> (int) COMMIT.invokeExact(model, change));
    }

    public void moveCorners(float[] xyz) {
        edit((arena, change) -> (int) MOVE_CORNERS.invokeExact(model, of(arena, xyz), count(xyz, 3), change));
    }

    public void derive() {
        edit((arena, change) -> (int) DERIVE.invokeExact(model, change));
    }

    public void beginDefer() {
        run(DEFER_BEGIN);
    }

    public void endDefer() {
        edit((arena, change) -> (int) DEFER_END.invokeExact(model, change));
    }

    private void run(MethodHandle handle) {
        try {
            handle.invokeExact(model);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    // ── The derived mesh ───────────────────────────────────────────────────────

    /** The derived mesh, or null before one. It keeps its contents when another one is derived. */
    public CendaMesh derived() {
        try {
            MemorySegment mesh = (MemorySegment) DERIVED_MESH.invokeExact(model);
            return mesh.equals(NULL) ? null : CendaMesh.adopt(mesh);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    public boolean isLive() {
        return plain((arena, none) -> (int) IS_LIVE.invokeExact(model)) == 1;
    }

    /** This mesh derived with another model's textures (null = none), leaving both alone. */
    public CendaMesh deriveWith(NativeModel textures, int stages) {
        MemorySegment with = textures != null ? textures.model : NULL;
        try {
            MemorySegment mesh = (MemorySegment) DERIVE_WITH.invokeExact(model, with, stages);
            if (mesh.equals(NULL)) throw new IllegalArgumentException(lastError());
            return CendaMesh.adopt(mesh);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** min x, y, z, max x, y, z; or null for an empty mesh. */
    public float[] bounds() {
        float[] out = new float[6];
        return plain((arena, none) -> {
            MemorySegment b = arena.allocate(F32, 6);
            int code = (int) BOUNDS.invokeExact(model, b);
            MemorySegment.copy(b, F32, 0, out, 0, 6);
            return code;
        }) == NONE ? null : out;
    }

    /** What a query that fills floats (and {@link #results}) made, or null when it does not apply. */
    private float[] ask(Call call) {
        float[][] out = new float[1][];
        return plain((arena, none) -> {
            int code = call.run(arena, NULL);
            if (code >= 0) out[0] = borrowFloats();
            results = borrowInts(RESULTS);
            return code;
        }) == NONE ? null : out[0];
    }

    /** {@code med_face_outlines}: positions; the {@link #results} say where each face's are. */
    public float[] faceOutlines() {
        return ask((arena, none) -> (int) FACE_OUTLINES.invokeExact(model));
    }

    public float[] edgeSegments() {
        return ask((arena, none) -> (int) EDGE_SEGMENTS.invokeExact(model));
    }

    /** Every x, then every y; or null. */
    public float[] faceInRegion(int face) {
        return ask((arena, none) -> (int) FACE_IN_REGION.invokeExact(model, face));
    }

    public int[] triangleTextures() {
        ask((arena, none) -> (int) TRIANGLE_TEXTURES.invokeExact(model));
        return results;
    }

    public int[] cornerSources() {
        ask((arena, none) -> (int) CORNER_SOURCES.invokeExact(model));
        return results;
    }

    // ── Shading ────────────────────────────────────────────────────────────────

    /** The changed corner-normal range: values is the full array, first/count are corner numbers. */
    public record NormalUpdate(short[] values, int first, int count) {
    }

    /** One row of {@code med_shading_info}. */
    public record ShadingSummary(int part, int faces, int smoothFaces, int sharpEdges, int customNormals,
                                 float autoSmoothDegrees, String key) {
    }

    public void shadeFaces(int[] faces, boolean smooth) {
        edit((arena, change) -> (int) SHADE_FACES.invokeExact(model, of(arena, faces), count(faces), smooth ? 1 : 0,
            change));
    }

    public void shadeParts(int[] parts, boolean smooth) {
        edit((arena, change) -> (int) SHADE_PARTS.invokeExact(model, of(arena, parts), count(parts), smooth ? 1 : 0,
            change));
    }

    public void shadeAuto(int[] parts, int[] faces, float degrees) {
        edit((arena, change) -> (int) SHADE_AUTO.invokeExact(model, of(arena, parts), count(parts), of(arena, faces),
            count(faces), degrees, change));
    }

    public void markSharp(int[] parts, float[] edges, boolean sharp) {
        edit((arena, change) -> (int) MARK_SHARP.invokeExact(model, of(arena, parts), count(parts), of(arena, edges),
            count(edges, 6), sharp ? 1 : 0, change));
    }

    public void clearSharp(int[] parts) {
        edit((arena, change) -> (int) CLEAR_SHARP.invokeExact(model, of(arena, parts), count(parts), change));
    }

    public void clearCustomNormals(int[] parts, int[] faces) {
        edit((arena, change) -> (int) CLEAR_CUSTOM_NORMALS.invokeExact(model, of(arena, parts), count(parts),
            of(arena, faces), count(faces), change));
    }

    public void clearShading() {
        edit((arena, change) -> (int) CLEAR_SHADING.invokeExact(model, change));
    }

    /**
     * The full corner-normal array and the range native code says changed. The array is copied only when native code
     * reports a change; an unchanged read returns the previous array without copying it.
     */
    public NormalUpdate cornerNormals() {
        return readCornerNormals(false);
    }

    /** The normals for a GPU upload, including changes somebody read through {@link #cornerNormals()} first. */
    public NormalUpdate cornerNormalsForUpload() {
        return readCornerNormals(true);
    }

    private NormalUpdate readCornerNormals(boolean forUpload) {
        NormalUpdate[] out = new NormalUpdate[1];
        plain((arena, none) -> {
            MemorySegment pointer = arena.allocate(ADDR);
            MemorySegment changed = arena.allocate(I32, 2);
            int n = (int) CORNER_NORMALS.invokeExact(model, pointer, changed);
            int first = changed.get(I32, 0);
            int count = changed.get(I32, 4);
            int oldCount = normals == null ? 0 : normals.length / 2;
            if (n <= 0) {
                normals = null;
                if (oldCount > 0 || normalsPendingFull || pendingNormalCount > 0) noteNormalChange(true, 0, 0, oldCount);
                out[0] = new NormalUpdate(null, 0, oldCount);
            } else {
                boolean resized = normals == null || normals.length != n * 2;
                if (resized || count > 0) {
                    normals = pointer.get(ADDR, 0).reinterpret(4L * n).toArray(I16);
                    if (resized) {
                        first = 0;
                        count = n;
                    }
                    noteNormalChange(resized, first, count, oldCount);
                }
                out[0] = new NormalUpdate(normals, first, count);
            }
            if (forUpload) out[0] = takePendingNormals();
            return n;
        });
        return out[0];
    }

    private void noteNormalChange(boolean full, int first, int count, int oldCount) {
        if (full) {
            normalsPendingFull = true;
            pendingNormalCount = Math.max(pendingNormalCount, oldCount);
            return;
        }
        if (normalsPendingFull || count <= 0) return;
        if (pendingNormalCount == 0) {
            pendingNormalFirst = first;
            pendingNormalCount = count;
            return;
        }
        int pendingEnd = pendingNormalFirst + pendingNormalCount;
        int end = first + count;
        if (first <= pendingEnd && pendingNormalFirst <= end) {
            pendingNormalFirst = Math.min(pendingNormalFirst, first);
            pendingNormalCount = Math.max(pendingEnd, end) - pendingNormalFirst;
        } else {
            normalsPendingFull = true;
        }
    }

    private NormalUpdate takePendingNormals() {
        NormalUpdate out;
        if (normalsPendingFull) {
            int count = normals != null ? normals.length / 2 : pendingNormalCount;
            out = new NormalUpdate(normals, 0, count);
        } else {
            out = new NormalUpdate(normals, pendingNormalFirst, pendingNormalCount);
        }
        normalsPendingFull = false;
        pendingNormalFirst = 0;
        pendingNormalCount = 0;
        return out;
    }

    /** Every part (or the unowned faces) that has faces or shading. */
    @SuppressWarnings("unchecked")
    public List<ShadingSummary> shadingSummary() {
        List<ShadingSummary>[] out = new List[1];
        plain((arena, none) -> {
            int n = check((int) SHADING_SUMMARY.invokeExact(model, NULL, 0));
            if (n == 0) {
                out[0] = List.of();
                return 0;
            }
            MemorySegment table = arena.allocate(SHADING_INFO_BYTES * n, 8);
            check((int) SHADING_SUMMARY.invokeExact(model, table, n));
            List<ShadingSummary> rows = new ArrayList<>(n);
            for (int i = 0; i < n; i++) {
                MemorySegment s = table.asSlice(SHADING_INFO_BYTES * i, SHADING_INFO_BYTES);
                rows.add(new ShadingSummary(s.get(I32, 0), s.get(I32, 4), s.get(I32, 8), s.get(I32, 12),
                    s.get(I32, 16), s.get(F32, 20), NativeApi.text(s.get(ADDR, 24))));
            }
            out[0] = rows;
            return n;
        });
        return out[0];
    }

    /** The native store of a part place, or NULL when it has none. */
    public MemorySegment partShading(int part) {
        try {
            MemorySegment h = (MemorySegment) PART_SHADING.invokeExact(model, part);
            if (h.equals(NULL)) {
                String error = lastError();
                if (error != null && !error.isEmpty()) throw new IllegalArgumentException(error);
            }
            return h;
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** Loads shading from a document whose mesh and parts match this model. */
    public void shadingLoad(OmoDocument doc, int fallback) {
        edit((arena, change) -> (int) SHADING_LOAD.invokeExact(model, doc.handle(), fallback, change));
    }

    /** Writes this model's shading into a document that already has the mesh and parts being saved. */
    public OMOFormat.ShadingData shadingSave(OmoDocument doc) {
        plain((arena, none) -> (int) SHADING_SAVE.invokeExact(model, doc.handle()));
        return doc.shading();
    }

    // ── Textures ───────────────────────────────────────────────────────────────

    private static final FaceTextureMapping.UVRotation[] TURNS = FaceTextureMapping.UVRotation.values();
    private static final MaterialDefinition.RenderLayer[] LAYERS = MaterialDefinition.RenderLayer.values();

    public void mapFaces(Collection<FaceTextureMapping> mappings) {
        texturesEpoch++;
        plain((arena, none) -> {
            MemorySegment table = arena.allocate(MAPPING_BYTES * Math.max(1, mappings.size()), 4);
            MemorySegment flags = arena.allocate(I32, Math.max(1, mappings.size()));
            int i = 0;
            for (FaceTextureMapping m : mappings) {
                writeMapping(table.asSlice(MAPPING_BYTES * i, MAPPING_BYTES), m);
                flags.setAtIndex(I32, i++, m.authoredUVs() ? 1 : 0);
            }
            return (int) MAP_FACES.invokeExact(model, table, flags, i);
        });
    }

    private static void writeMapping(MemorySegment s, FaceTextureMapping m) {
        FaceTextureMapping.UVRegion r = m.uvRegion() != null ? m.uvRegion() : FaceTextureMapping.FULL_REGION;
        s.set(I32, 0, m.faceId());
        s.set(I32, 4, m.materialId());
        s.set(F32, 8, r.u0());
        s.set(F32, 12, r.v0());
        s.set(F32, 16, r.u1());
        s.set(F32, 20, r.v1());
        s.set(I32, 24, m.uvRotation() != null ? m.uvRotation().degrees() : 0);
        s.set(I32, 28, m.autoResize() ? 1 : 0);
    }

    public List<FaceTextureMapping> mappings() {
        List<FaceTextureMapping> out = new ArrayList<>();
        plain((arena, none) -> {
            int n = (int) MAPPINGS.invokeExact(model, NULL, NULL, 0);
            MemorySegment table = arena.allocate(MAPPING_BYTES * Math.max(1, n), 4);
            MemorySegment flags = arena.allocate(I32, Math.max(1, n));
            n = (int) MAPPINGS.invokeExact(model, table, flags, n);
            for (int i = 0; i < n; i++) {
                MemorySegment s = table.asSlice(MAPPING_BYTES * i, MAPPING_BYTES);
                out.add(new FaceTextureMapping(s.get(I32, 0), s.get(I32, 4),
                    new FaceTextureMapping.UVRegion(s.get(F32, 8), s.get(F32, 12), s.get(F32, 16), s.get(F32, 20)),
                    TURNS[s.get(I32, 24) / 90], s.get(I32, 28) != 0, flags.getAtIndex(I32, i) != 0));
            }
            return n;
        });
        return out;
    }

    public boolean unmapFace(int face) {
        texturesEpoch++;
        return plain((arena, none) -> (int) UNMAP_FACE.invokeExact(model, face)) != NONE;
    }

    /** @return how many of the materials were unknown, and the default one took their place */
    public int mapWhole(int[] faces, int[] materials) {
        texturesEpoch++;
        return plain((arena, none) -> (int) MAP_WHOLE.invokeExact(model, of(arena, faces), of(arena, materials), count(faces)));
    }

    public void splitMapping(int face, int first, int second, float t, boolean alongU) {
        texturesEpoch++;
        plain((arena, none) -> (int) SPLIT_MAPPING.invokeExact(model, face, first, second, t, alongU ? 1 : 0));
    }

    public void renumberMappings(Map<Integer, Integer> oldToNew) {
        texturesEpoch++;
        int[] pairs = new int[oldToNew.size() * 2];
        int i = 0;
        for (Map.Entry<Integer, Integer> e : oldToNew.entrySet()) {
            pairs[i++] = e.getKey();
            pairs[i++] = e.getValue();
        }
        plain((arena, none) -> (int) RENUMBER.invokeExact(model, of(arena, pairs), pairs.length / 2));
    }

    public void setMaterial(MaterialDefinition m) {
        texturesEpoch++;
        plain((arena, none) -> {
            MemorySegment s = arena.allocate(MATERIAL_BYTES, 8);
            s.set(I32, 0, m.materialId());
            s.set(I32, 4, m.textureId());
            s.set(I32, 8, m.renderLayer().ordinal());
            s.set(I32, 12, m.properties().emissive() ? 1 : 0);
            s.set(I32, 16, m.properties().tintColor());
            float[] base = m.properties().baseColor();
            if (base != null) {
                s.set(I32, 20, 1);
                MemorySegment.copy(base, 0, s, F32, 24, 4);
            }
            s.set(ADDR, 40, arena.allocateFrom(m.name()));
            return (int) SET_MATERIAL.invokeExact(model, s);
        });
    }

    public boolean removeMaterial(int id) {
        texturesEpoch++;
        return plain((arena, none) -> (int) REMOVE_MATERIAL.invokeExact(model, id)) != NONE;
    }

    public List<MaterialDefinition> materials() {
        List<MaterialDefinition> out = new ArrayList<>();
        plain((arena, none) -> {
            int n = (int) MATERIAL_COUNT.invokeExact(model);
            MemorySegment s = arena.allocate(MATERIAL_BYTES, 8);
            for (int i = 0; i < n; i++) {
                check((int) MATERIAL_AT.invokeExact(model, i, s));
                float[] base = s.get(I32, 20) != 0 ? s.asSlice(24, 16).toArray(F32) : null;
                out.add(new MaterialDefinition(s.get(I32, 0), NativeApi.text(s.get(ADDR, 40)), s.get(I32, 4),
                    LAYERS[s.get(I32, 8)],
                    new MaterialDefinition.MaterialProperties(s.get(I32, 12) != 0, s.get(I32, 16), base)));
            }
            return n;
        });
        return out;
    }

    public void clearTextures() {
        texturesEpoch++;
        run(CLEAR_TEXTURES);
    }

    public int adoptAuthoredUVs(float tolerance) {
        texturesEpoch++;
        return plain((arena, none) -> (int) ADOPT_UVS.invokeExact(model, tolerance));
    }

    /** @param stats gets shelves, share of the texture used */
    public int packUVs(float[] stats) {
        texturesEpoch++;
        return plain((arena, none) -> {
            MemorySegment s = arena.allocate(F32, 2);
            int faces = (int) PACK_UVS.invokeExact(model, s);
            MemorySegment.copy(s, F32, 0, stats, 0, 2);
            return faces;
        });
    }

    /** Normal of the first {@code count} positions, not of unit length; 0 0 0 when they have none. */
    public static float[] polygonNormal(float[] xyz, int count) {
        return polygon(POLYGON_NORMAL, xyz, count, 3);
    }

    /** {@code med_flatten_polygon} of the first {@code count} positions: every x, then every y; or null. */
    public static float[] flattenPolygon(float[] xyz, int count) {
        return polygon(FLATTEN, xyz, count, count * 2);
    }

    /** Width, height; or null. */
    public static float[] polygonSize(float[] xyz, int count) {
        return polygon(POLYGON_SIZE, xyz, count, 2);
    }

    private static float[] polygon(MethodHandle function, float[] xyz, int count, int floats) {
        API.require();
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment out = arena.allocate(F32, floats);
            return check((int) function.invokeExact(of(arena, xyz), count, out)) == NONE ? null : out.toArray(F32);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    // ── Parts ──────────────────────────────────────────────────────────────────

    /** Resolvers by model number. Native code gets the number, so that its one stub keeps no model alive. */
    private static final Map<Long, WeakReference<NativeModel>> PARENTS = new ConcurrentHashMap<>();
    private static final AtomicLong NUMBERS = new AtomicLong();
    private static final MemorySegment PARENT_STUB = parentStub();
    private final long key = NUMBERS.incrementAndGet();
    private Function<String, Matrix4f> parents;

    private static MemorySegment parentStub() {
        try {
            return Linker.nativeLinker().upcallStub(
                MethodHandles.lookup().findStatic(NativeModel.class, "parentMatrix",
                    MethodType.methodType(int.class, MemorySegment.class, MemorySegment.class, MemorySegment.class)),
                FunctionDescriptor.of(I32, ADDR, ADDR, ADDR), Arena.global());
        } catch (ReflectiveOperationException e) {
            throw new ExceptionInInitializerError(e);
        }
    }

    /** Called by native code: nothing may escape. */
    private static int parentMatrix(MemorySegment number, MemorySegment id, MemorySegment out) {
        try {
            WeakReference<NativeModel> ref = PARENTS.get(number.address());
            NativeModel m = ref != null ? ref.get() : null;
            Matrix4f matrix = m != null && m.parents != null ? m.parents.apply(NativeApi.text(id)) : null;
            if (matrix == null) return -1;
            write(matrix, out.reinterpret(64), 0);
            return matrix.properties();
        } catch (Throwable t) {
            logger.error("Parent matrix unavailable; the part hangs from nothing", t);
            return -1;
        }
    }

    /** World matrices of parents that are no parts (null = there are none). */
    public void setParents(Function<String, Matrix4f> resolver) {
        parents = resolver;
        PARENTS.put(key, new WeakReference<>(this));
        MemorySegment stub = resolver != null ? PARENT_STUB : NULL;
        try {
            SET_PARENTS.invokeExact(model, stub, MemorySegment.ofAddress(key));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    private static void write(Matrix4f m, MemorySegment out, long offset) {
        float[] v = m.get(new float[16]);
        MemorySegment.copy(v, 0, out, F32, offset, 16);
    }

    private static Matrix4f readMatrix(MemorySegment s, int properties) {
        return new Matrix4f().set(s.toArray(F32)).assume(properties);
    }

    public List<ModelPartDescriptor> parts() {
        List<ModelPartDescriptor> out = new ArrayList<>();
        plain((arena, none) -> {
            int n = (int) PART_COUNT.invokeExact(model);
            MemorySegment p = arena.allocate(PART_BYTES, 8);
            for (int i = 0; i < n; i++) {
                check((int) PART_AT.invokeExact(model, i, p));
                MeshRange range = p.get(I32, 88) == 0 ? null : new MeshRange(p.get(I32, 92), p.get(I32, 96), p.get(I32, 100),
                    p.get(I32, 104), p.get(I32, 108), p.get(I32, 112));
                out.add(new ModelPartDescriptor(NativeApi.text(p.get(ADDR, 0)), NativeApi.text(p.get(ADDR, 8)),
                    new PartTransform(vector(p, 32), vector(p, 44), vector(p, 56), vector(p, 68)), range,
                    p.get(I32, 80) != 0, p.get(I32, 84) != 0, NativeApi.text(p.get(ADDR, 16)),
                    NativeApi.text(p.get(ADDR, 24))));
            }
            return n;
        });
        return out;
    }

    private static Vector3f vector(MemorySegment s, long offset) {
        return new Vector3f(s.get(F32, offset), s.get(F32, offset + 4), s.get(F32, offset + 8));
    }

    /** Changes with the part's geometry. */
    public long geometryRevision(int part) {
        long[] out = new long[1];
        plain((arena, none) -> {
            MemorySegment p = arena.allocate(PART_BYTES, 8);
            int code = (int) PART_AT.invokeExact(model, part, p);
            out[0] = p.get(I64, 120);
            return code;
        });
        return out[0];
    }

    public PartGeometry geometry(int part) {
        PartGeometry[] out = new PartGeometry[1];
        plain((arena, none) -> {
            MemorySegment g = arena.allocate(GEOMETRY_BYTES, 8);
            int code = check((int) PART_GEOMETRY.invokeExact(model, part, g));
            out[0] = readGeometry(g);
            return code;
        });
        return out[0];
    }

    private static PartGeometry readGeometry(MemorySegment g) {
        int vertices = g.get(I32, 32), indices = g.get(I32, 36), triangles = g.get(I32, 40);
        float[] positions = floats(g.get(ADDR, 0), vertices * 3);
        return new PartGeometry(positions != null ? positions : new float[0], floats(g.get(ADDR, 8), vertices * 2),
            indices == 0 ? new int[0] : ints(g.get(ADDR, 16), indices), ints(g.get(ADDR, 24), triangles),
            vertices, indices, g.get(I32, 44));
    }

    private static void writeGeometry(Arena arena, MemorySegment g, PartGeometry geometry, String part) {
        if (geometry == null || geometry.vertices() == null || geometry.indices() == null) {
            throw new IllegalArgumentException("Part '" + part + "' geometry is missing vertices or indices");
        }
        int vertices = geometry.vertices().length / 3;
        if (geometry.texCoords() != null && geometry.texCoords().length < vertices * 2) {
            throw new IllegalArgumentException("Part '" + part + "' geometry is inconsistent: " + geometry.texCoords().length
                + " UV values for " + vertices + " vertices");
        }
        g.set(ADDR, 0, of(arena, geometry.vertices()));
        g.set(ADDR, 8, of(arena, geometry.texCoords()));
        g.set(ADDR, 16, of(arena, geometry.indices()));
        g.set(ADDR, 24, of(arena, geometry.triangleToFaceId()));
        g.set(I32, 32, vertices);
        g.set(I32, 36, geometry.indices().length);
        g.set(I32, 40, count(geometry.triangleToFaceId()));
        g.set(I32, 44, geometry.faceCount());
    }

    private static void writePart(Arena arena, MemorySegment p, ModelPartDescriptor part) {
        p.set(ADDR, 0, of(arena, part.id()));
        p.set(ADDR, 8, of(arena, part.name()));
        p.set(ADDR, 16, of(arena, part.parentId()));
        p.set(ADDR, 24, of(arena, part.boneId()));
        writePlacement(p, 32, part.transform());
        p.set(I32, 80, part.visible() ? 1 : 0);
        p.set(I32, 84, part.locked() ? 1 : 0);
    }

    private static void writePlacement(MemorySegment s, long offset, PartTransform t) {
        for (Vector3f v : new Vector3f[] {t.origin(), t.position(), t.rotation(), t.scale()}) {
            s.set(F32, offset, v.x);
            s.set(F32, offset + 4, v.y);
            s.set(F32, offset + 8, v.z);
            offset += 12;
        }
    }

    public int addPart(ModelPartDescriptor part, PartGeometry geometry) {
        return edit((arena, change) -> {
            MemorySegment p = arena.allocate(PART_BYTES, 8);
            MemorySegment g = arena.allocate(GEOMETRY_BYTES, 8);
            writePart(arena, p, part);
            writeGeometry(arena, g, geometry, part.name());
            return (int) PART_ADD.invokeExact(model, p, g, change);
        });
    }

    public void replaceParts(List<ModelPartDescriptor> parts, Map<String, PartGeometry> geometry) {
        edit((arena, change) -> {
            int n = parts.size();
            MemorySegment p = arena.allocate(PART_BYTES * Math.max(1, n), 8);
            MemorySegment g = arena.allocate(GEOMETRY_BYTES * Math.max(1, n), 8);
            for (int i = 0; i < n; i++) {
                ModelPartDescriptor part = parts.get(i);
                writePart(arena, p.asSlice(PART_BYTES * i, PART_BYTES), part);
                writeGeometry(arena, g.asSlice(GEOMETRY_BYTES * i, GEOMETRY_BYTES), geometry.get(part.id()), part.name());
            }
            return (int) PARTS_REPLACE.invokeExact(model, p, g, n, change);
        });
    }

    public int duplicatePart(int part, String newId) {
        return edit((arena, change) -> (int) PART_DUPLICATE.invokeExact(model, part, of(arena, newId), change));
    }

    public int mergeParts(int[] parts, String newId, String name) {
        return edit((arena, change) -> (int) PARTS_MERGE.invokeExact(model, of(arena, parts), parts.length, of(arena, newId),
            of(arena, name), change));
    }

    public void removePart(int part) {
        edit((arena, change) -> (int) PART_REMOVE.invokeExact(model, part, change));
    }

    public void renamePart(int part, String name) {
        partsEpoch++;
        plain((arena, none) -> (int) PART_RENAME.invokeExact(model, part, of(arena, name)));
    }

    public void lockPart(int part, boolean locked) {
        partsEpoch++;
        plain((arena, none) -> (int) PART_LOCK.invokeExact(model, part, locked ? 1 : 0));
    }

    public void showPart(int part, boolean visible) {
        edit((arena, change) -> (int) PART_SHOW.invokeExact(model, part, visible ? 1 : 0, change));
    }

    public boolean attachPart(int part, String parent) {
        return edit((arena, change) -> (int) PART_ATTACH.invokeExact(model, part, of(arena, parent), change)) != NONE;
    }

    /** @return the parts that moved; locked and unchanged ones did not */
    public int[] transformParts(int[] parts, List<PartTransform> transforms) {
        edit((arena, change) -> {
            MemorySegment t = arena.allocate(F32, PLACEMENT_FLOATS * Math.max(1, parts.length));
            for (int i = 0; i < parts.length; i++) writePlacement(t, 4 * PLACEMENT_FLOATS * i, transforms.get(i));
            return (int) PARTS_TRANSFORM.invokeExact(model, of(arena, parts), t, parts.length, change);
        });
        return results;
    }

    public boolean setGeometry(int part, PartGeometry geometry, String name) {
        return edit((arena, change) -> {
            MemorySegment g = arena.allocate(GEOMETRY_BYTES, 8);
            writeGeometry(arena, g, geometry, name);
            return (int) PART_SET_GEOMETRY.invokeExact(model, part, g, change);
        }) != NONE;
    }

    public int movePartVertex(int part, int vertex, float x, float y, float z) {
        return edit((arena, change) -> (int) PART_MOVE_VERTEX.invokeExact(model, part, vertex,
            arena.allocateFrom(F32, x, y, z), change));
    }

    public void takeCorners(int[] corners, float[] xyz, int count) {
        partsEpoch++;
        plain((arena, none) -> (int) TAKE_CORNERS.invokeExact(model, of(arena, corners), of(arena, xyz), count));
    }

    /** World matrix of a part now, or the one it was baked with (null = hidden). */
    public Matrix4f partMatrix(int part, boolean baked) {
        Matrix4f[] out = new Matrix4f[1];
        plain((arena, none) -> {
            MemorySegment m = arena.allocate(F32, 16);
            int properties = check(baked ? (int) PART_BAKED.invokeExact(model, part, m)
                : (int) PART_WORLD.invokeExact(model, part, m));
            if (properties != NONE) out[0] = readMatrix(m, properties);
            return properties;
        });
        return out[0];
    }

    public void holdParts() {
        run(PARTS_HOLD);
    }

    public boolean releaseParts() {
        return edit((arena, change) -> (int) PARTS_RELEASE.invokeExact(model, change)) == 1;
    }

    /** @param pending something moved inside a hold */
    public record PartsState(int holds, boolean pending, long bakes) {
    }

    public PartsState partsState() {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment s = arena.allocate(16, 8);
            PARTS_STATE.invokeExact(model, s, s.asSlice(4), s.asSlice(8));
            return new PartsState(s.get(I32, 0), s.get(I32, 4) != 0, s.get(I64, 8));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    public void parentsMoved(boolean onlyPosed) {
        edit((arena, change) -> (int) PARENTS_MOVED.invokeExact(model, onlyPosed ? POSED : 0, change));
    }

    public void bake() {
        edit((arena, change) -> (int) PARTS_BAKE.invokeExact(model, change));
    }

    public boolean bakeIfMoved() {
        return edit((arena, change) -> (int) BAKE_IF_MOVED.invokeExact(model, change)) == 1;
    }

    /** The parts as they were last baked; the {@link #results} are the (old, new) face ids that moved. */
    public PartGeometry lastBake() {
        PartGeometry[] out = new PartGeometry[1];
        plain((arena, none) -> {
            MemorySegment g = arena.allocate(GEOMETRY_BYTES, 8);
            int code = check((int) LAST_BAKE.invokeExact(model, g));
            out[0] = readGeometry(g);
            results = borrowInts(RESULTS);
            return code;
        });
        return out[0];
    }

    // ── Palette ────────────────────────────────────────────────────────────────

    /** @param slots palette slots in use */
    public record Binding(PackedSkin skin, int slots) {
    }

    /** @param skins one per part, null entries = none; or null */
    public Binding bindPalette(PackedSkin[] skins) {
        Binding[] out = new Binding[1];
        plain((arena, none) -> {
            MemorySegment table = NULL;
            if (skins != null && skins.length > 0) {
                table = arena.allocate(24L * skins.length, 8);
                for (int i = 0; i < skins.length; i++) {
                    if (skins[i] == null) continue;
                    table.set(ADDR, 24L * i, of(arena, skins[i].ranges()));
                    table.set(ADDR, 24L * i + 8, arena.allocateFrom(I16, skins[i].influences()));
                    table.set(I32, 24L * i + 16, skins[i].vertexCount());
                }
            }
            MemorySegment b = arena.allocate(32, 8);
            int code = check((int) PALETTE_BIND.invokeExact(model, table, skins != null ? skins.length : 0, b));
            int corners = b.get(I32, 16), influences = b.get(I32, 20);
            int[] ranges = corners == 0 ? new int[0] : ints(b.get(ADDR, 0), corners * 2);
            short[] records = influences == 0 ? new short[0] : b.get(ADDR, 8).reinterpret(4L * influences).toArray(I16);
            out[0] = new Binding(new PackedSkin(ranges, records), b.get(I32, 24));
            return code;
        });
        return out[0];
    }

    /**
     * Writes the slots' matrices.
     *
     * @param joints   what each joint does to its skin, null = no such joint; null array = no pose
     * @param partRest each part's world matrix at rest, null = where it is
     * @param out      room for every slot
     * @return true when a slot is not {@code base}
     */
    public boolean fillPalette(Matrix4f base, Matrix4f[] joints, Matrix4f[] partRest, MemorySegment out, int slots) {
        return plain((arena, none) -> {
            MemorySegment pose = NULL;
            if (joints != null) {
                pose = arena.allocate(40, 8);
                writeMatrices(arena, pose, 0, joints);
                writeMatrices(arena, pose, 16, partRest);
                pose.set(I32, 32, joints.length);
                pose.set(I32, 36, partRest.length);
            }
            MemorySegment b = arena.allocate(F32, 16);
            write(base, b, 0);
            return (int) PALETTE_FILL.invokeExact(model, b, base.properties(), pose, out, slots);
        }) == 1;
    }

    private static void writeMatrices(Arena arena, MemorySegment pose, long offset, Matrix4f[] matrices) {
        MemorySegment values = arena.allocate(F32, 16L * Math.max(1, matrices.length));
        MemorySegment properties = arena.allocate(I32, Math.max(1, matrices.length));
        for (int i = 0; i < matrices.length; i++) {
            if (matrices[i] != null) write(matrices[i], values, 64L * i);
            properties.setAtIndex(I32, i, matrices[i] != null ? matrices[i].properties() : -1);
        }
        pose.set(ADDR, offset, values);
        pose.set(ADDR, offset + 8, properties);
    }

    // ── Snapshots ──────────────────────────────────────────────────────────────

    /** The mesh, its textures, its parts and its shading. Never changes. */
    public static final class Snapshot {
        private final MemorySegment snapshot;

        private Snapshot(MemorySegment snapshot) {
            this.snapshot = snapshot;
            CLEANER.register(this, new Destroy(SNAPSHOT_DESTROY, snapshot, () -> { }));
        }

        public boolean sameAs(Snapshot other) {
            try {
                return check((int) SAME_SNAPSHOT.invokeExact(snapshot, other.snapshot)) == 1;
            } catch (Throwable t) {
                throw NativeApi.rethrow(t);
            }
        }
    }

    public Snapshot capture() {
        try {
            MemorySegment s = (MemorySegment) CAPTURE.invokeExact(model);
            if (s.equals(NULL)) throw new IllegalStateException(lastError());
            return new Snapshot(s);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /**
     * @param since null = everything as it was. Else what somebody went to from {@code s}, the other end of an undo step: of the
     *              parts only what differs between the two goes back
     */
    public void restore(Snapshot s, Snapshot since) {
        MemorySegment other = since != null ? since.snapshot : NULL;
        edit((arena, change) -> (int) RESTORE.invokeExact(model, s.snapshot, other, change));
    }

    // ── Shapes, winding ────────────────────────────────────────────────────────

    public static PartGeometry shape(int shape, Vector3f size) {
        API.require();
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment g = arena.allocate(GEOMETRY_BYTES, 8);
            check((int) SHAPE.invokeExact(shape, of(arena, size), g));
            return readGeometry(g);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** {@code med_face_winding}. */
    public record FaceWinding(int face, int orientation, int method, boolean degenerate, boolean nonPlanar, float[] normal,
                              float area) {
    }

    /** {@code med_winding}. */
    public record Winding(boolean closed, int reason, float volume, List<FaceWinding> faces) {
    }

    public Winding analyzeWinding() {
        Winding[] out = new Winding[1];
        plain((arena, none) -> {
            MemorySegment w = arena.allocate(24, 8);
            int code = check((int) WINDING.invokeExact(model, w));
            int n = w.get(I32, 12);
            MemorySegment all = w.get(ADDR, 16).reinterpret(36L * n);
            List<FaceWinding> faces = new ArrayList<>(n);
            for (int i = 0; i < n; i++) {
                MemorySegment f = all.asSlice(36L * i, 36);
                faces.add(new FaceWinding(f.get(I32, 0), f.get(I32, 4), f.get(I32, 8), f.get(I32, 12) != 0, f.get(I32, 16) != 0,
                    new float[] {f.get(F32, 20), f.get(F32, 24), f.get(F32, 28)}, f.get(F32, 32)));
            }
            out[0] = new Winding(w.get(I32, 0) != 0, w.get(I32, 4), w.get(F32, 8), faces);
            return code;
        });
        return out[0];
    }
}
