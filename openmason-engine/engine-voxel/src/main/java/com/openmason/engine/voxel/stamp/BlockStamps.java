package com.openmason.engine.voxel.stamp;

import com.openmason.engine.cenda.NativeApi;
import com.openmason.engine.format.mesh.ParsedMeshData;
import com.openmason.engine.voxel.tiles.BlockTiles;
import com.openmason.engine.voxel.world.CubeWorld;
import com.openmason.engine.voxel.world.CubeWorld.FaceTexture;
import com.openmason.engine.voxel.world.CubeWorld.ModelQuad;

import java.lang.foreign.AddressLayout;
import java.lang.foreign.Arena;
import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.lang.invoke.MethodHandle;
import java.lang.ref.Cleaner;
import java.lang.ref.Reference;
import java.util.ArrayList;
import java.util.List;

/**
 * The stamps of a game's blocks: each block's model as the faces the native mesher places (native:
 * {@code mason/stamp.h}, #219, where the rules are). A stamp is a number of this set.
 *
 * <pre>{@code
 * BlockStamps stamps = new BlockStamps();
 * int stairs = stamps.bake(mesh, tiles, blockId, null);
 * stamps.put(blockId, null, stairs);
 * stamps.put(blockId, "east", stamps.turned(stairs, 3));
 * stamps.bind(world, List.of(new Binding(stairs, 1, Look.OPAQUE, blockId, -1, 0)));
 * }</pre>
 *
 * One thread adds and names stamps; after that any thread may read and bind them. The native set goes with this object.
 */
public final class BlockStamps {

    /** Must equal {@code MBS_ABI_VERSION} in stamp.h (build-kernels.sh greps this spelling). */
    static final int EXPECTED_ABI = 1;

    /** No stamp. */
    public static final int NONE = -1;

    /** The sides of a cell: {@code cv_quad}'s faces. */
    public static final int TOP = 0, BOTTOM = 1, NORTH = 2, SOUTH = 3, EAST = 4, WEST = 5;
    /** {@link #occludes} of a stamp that fills every side. */
    public static final int ALL_SIDES = 0x3F;

    /** What {@link #cube} says: a plain unit cube, and one that has geometry poking out of it. */
    public static final int CUBE = 1, CUBE_WITH_RELIEF = 2;

    static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;
    static final AddressLayout ADDR = ValueLayout.ADDRESS;

    private static final int ERR_ARG = -2;
    private static final int BUCKETS = 48, VERTEX_FLOATS = 9, QUAD_BYTES = 96, BINDING_BYTES = 40;

    static final NativeApi API = NativeApi.open("Mason block stamps", "mbs_abi_version", EXPECTED_ABI);
    private static final MethodHandle LAST_ERROR = API.function("mbs_last_error", FunctionDescriptor.of(ADDR));
    private static final MethodHandle CUBE_FACE = API.function("mbs_cube_face", FunctionDescriptor.of(I32, I32));
    private static final MethodHandle CREATE = API.function("mbs_create", FunctionDescriptor.of(ADDR));
    private static final MethodHandle DESTROY = API.function("mbs_destroy", FunctionDescriptor.ofVoid(ADDR));
    private static final MethodHandle BAKE = API.function("mbs_bake", FunctionDescriptor.of(I32, ADDR, ADDR, ADDR));
    private static final MethodHandle EMPTY = API.function("mbs_empty", FunctionDescriptor.of(I32, ADDR));
    private static final MethodHandle TURN = API.function("mbs_turn", FunctionDescriptor.of(I32, ADDR, I32, I32));
    private static final MethodHandle FLIP = API.function("mbs_flip", FunctionDescriptor.of(I32, ADDR, I32));
    private static final MethodHandle OTHER_HALF =
        API.function("mbs_other_half", FunctionDescriptor.of(I32, ADDR, I32, I32));
    private static final MethodHandle JOIN = API.function("mbs_join", FunctionDescriptor.of(I32, ADDR, I32, I32));
    private static final MethodHandle SAME = API.function("mbs_same", FunctionDescriptor.of(I32, ADDR, I32, I32));
    private static final MethodHandle OCCLUDES = API.function("mbs_occludes", FunctionDescriptor.of(I32, ADDR, I32));
    private static final MethodHandle IS_CUBE = API.function("mbs_cube", FunctionDescriptor.of(I32, ADDR, I32));
    private static final MethodHandle VERTICES =
        API.function("mbs_vertices", FunctionDescriptor.of(I32, ADDR, I32, ADDR, ADDR, I32));
    private static final MethodHandle PUT = API.function("mbs_put", FunctionDescriptor.of(I32, ADDR, I32, ADDR, I32));
    private static final MethodHandle FIND = API.function("mbs_find", FunctionDescriptor.of(I32, ADDR, I32, ADDR));
    private static final MethodHandle STATES =
        API.function("mbs_states", FunctionDescriptor.of(I32, ADDR, I32, ADDR, I32));
    private static final MethodHandle WITH_STATE =
        API.function("mbs_with_state", FunctionDescriptor.of(I32, ADDR, ADDR, ADDR, ADDR, I32));
    private static final MethodHandle QUADS =
        API.function("mbs_quads", FunctionDescriptor.of(I32, ADDR, I32, ADDR, ADDR, I32, ADDR));
    private static final MethodHandle BIND = API.function("mbs_bind", FunctionDescriptor.of(I32, ADDR, ADDR, ADDR, I32));
    private static final MethodHandle FACE_TEXTURES =
        API.function("mbs_face_textures", FunctionDescriptor.of(I32, ADDR, I32, I32, ADDR));
    private static final MethodHandle BIND_FACES =
        API.function("mbs_bind_faces", FunctionDescriptor.of(I32, ADDR, I32, I32, ADDR, I32));
    private static final MethodHandle IS_UPRIGHT = API.function("mbs_is_upright", FunctionDescriptor.of(I32, ADDR));
    private static final MethodHandle STEPS = API.function("mbs_steps", FunctionDescriptor.of(I32, ADDR, ADDR, I32));

    private static final Cleaner CLEANER = Cleaner.create();

    private final MemorySegment set;

    public BlockStamps() {
        API.require();
        try {
            set = (MemorySegment) CREATE.invokeExact();
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
        if (set.equals(MemorySegment.NULL)) throw new IllegalStateException(lastError());
        MemorySegment mine = set;
        CLEANER.register(this, () -> destroy(mine));
    }

    private static void destroy(MemorySegment set) {
        try {
            DESTROY.invokeExact(set);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** Whether the native library is there and fits. */
    public static boolean isAvailable() {
        return API.available();
    }

    /** The cube face id (OMO 1.10: 0 front -Z, 1 back, 2 -X, 3 +X, 4 top, 5 bottom) of a side. */
    public static int cubeFace(int side) {
        API.require();
        try {
            return check((int) CUBE_FACE.invokeExact(side));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    // ---- stamps ----------------------------------------------------------------------------------------------------

    /**
     * The layers of a mesh's faces where no {@link BlockTiles} has them.
     *
     * @param sides    by side
     * @param authored authored face ids that have a layer of their own ({@code layers}); any other one has its side's
     */
    public record FaceLayers(int[] sides, int[] authored, int[] layers) {
        public FaceLayers {
            if (sides.length != 6 || authored.length != layers.length) {
                throw new IllegalArgumentException("six sides, and a layer for every authored face");
            }
        }

        public FaceLayers(int... sides) {
            this(sides, new int[0], new int[0]);
        }
    }

    /** A mesh's stamp, with the layers {@code tiles} holds for the block in that state. */
    public int bake(ParsedMeshData mesh, BlockTiles tiles, int block, String state) {
        try (Arena arena = Arena.ofConfined()) {
            return bake(mesh(arena, mesh), layers(arena, tiles, block, state));
        }
    }

    /** A mesh's stamp, with these layers. */
    public int bake(ParsedMeshData mesh, FaceLayers layers) {
        try (Arena arena = Arena.ofConfined()) {
            return bake(mesh(arena, mesh), layers(arena, layers));
        }
    }

    private int bake(MemorySegment mesh, MemorySegment layers) {
        try {
            return check((int) BAKE.invokeExact(set, mesh, layers));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        } finally {
            Reference.reachabilityFence(this);
        }
    }

    /** One that draws nothing and hides nothing. */
    public int empty() {
        try {
            return check((int) EMPTY.invokeExact(set));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        } finally {
            Reference.reachabilityFence(this);
        }
    }

    /** Turned quarter turns about +Y, one taking south to east; the stamp itself for none. */
    public int turned(int stamp, int quarterTurns) {
        return call(TURN, stamp, quarterTurns);
    }

    /** Turned top to bottom, for a shape that can hang. */
    public int flipped(int stamp) {
        return call(FLIP, stamp);
    }

    /** One that fills half of its cell, in the half at {@code side}; its texture goes on there instead of repeating. */
    public int otherHalf(int stamp, int side) {
        return call(OTHER_HALF, stamp, side);
    }

    /** Two halves in one cell, without the two faces that touch. */
    public int joined(int half, int other) {
        return call(JOIN, half, other);
    }

    /** Whether two have the same faces, layers included. */
    public boolean same(int a, int b) {
        return call(SAME, a, b) != 0;
    }

    /** The sides (bit = side) whose plane the stamp fills, so that it hides the neighbour's face there. */
    public int occludes(int stamp) {
        return call(OCCLUDES, stamp);
    }

    /** {@link #CUBE} or {@link #CUBE_WITH_RELIEF} when the stamp is a plain unit cube, a layer a side; else 0. */
    public int cube(int stamp) {
        return call(IS_CUBE, stamp);
    }

    /**
     * A stamp's triangles.
     *
     * @param counts   the vertices of each of 48 buckets, in the order they come: the flush faces by side, the interior ones by
     *                 the side they point along, then what pokes out through each side by the side it points along
     * @param vertices nine floats each: position from the cell's middle, normal, u, v, layer
     */
    public record Geometry(int[] counts, float[] vertices) {
    }

    public Geometry geometry(int stamp) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment counts = arena.allocate(I32, BUCKETS);
            int n = check((int) VERTICES.invokeExact(set, stamp, counts, MemorySegment.NULL, 0));
            MemorySegment out = arena.allocate(F32, Math.max(1, (long) n * VERTEX_FLOATS));
            check((int) VERTICES.invokeExact(set, stamp, counts, out, n));
            return new Geometry(counts.toArray(I32), out.asSlice(0, 4L * n * VERTEX_FLOATS).toArray(F32));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        } finally {
            Reference.reachabilityFence(this);
        }
    }

    // ---- names -----------------------------------------------------------------------------------------------------

    /** Names a block's stamp in a state; {@code state} null is the block without one. */
    public void put(int block, String state, int stamp) {
        try (Arena arena = Arena.ofConfined()) {
            check((int) PUT.invokeExact(set, block, text(arena, state), stamp));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        } finally {
            Reference.reachabilityFence(this);
        }
    }

    /** The stamp a block has under exactly that name, or {@link #NONE}. */
    public int find(int block, String state) {
        try (Arena arena = Arena.ofConfined()) {
            int stamp = (int) FIND.invokeExact(set, block, text(arena, state));
            return stamp == NONE ? NONE : check(stamp);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        } finally {
            Reference.reachabilityFence(this);
        }
    }

    /** What a block shows in a state: the state's stamp, or the block's own when the state has none. */
    public int get(int block, String state) {
        int stamp = find(block, state);
        return stamp != NONE || state == null ? stamp : find(block, null);
    }

    /** The states a block has stamps under, in the order they were named. */
    public List<String> states(int block) {
        try (Arena arena = Arena.ofConfined()) {
            int bytes = check((int) STATES.invokeExact(set, block, MemorySegment.NULL, 0));
            MemorySegment out = arena.allocate(Math.max(1, bytes));
            check((int) STATES.invokeExact(set, block, out, bytes));
            List<String> names = new ArrayList<>();
            for (long at = 0; at < bytes; ) {
                String name = out.getString(at);
                names.add(name);
                at += name.getBytes(java.nio.charset.StandardCharsets.UTF_8).length + 1;
            }
            return names;
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        } finally {
            Reference.reachabilityFence(this);
        }
    }

    /** A block and its stamp. */
    public record Named(int block, int stamp) {
    }

    /** Every block with a stamp under {@code state} that is not its own without a state, by block id. */
    public List<Named> withState(String state) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment name = arena.allocateFrom(state);
            int n = check((int) WITH_STATE.invokeExact(set, name, MemorySegment.NULL, MemorySegment.NULL, 0));
            if (n == 0) return List.of();
            MemorySegment blocks = arena.allocate(I32, n), stamps = arena.allocate(I32, n);
            check((int) WITH_STATE.invokeExact(set, name, blocks, stamps, n));
            List<Named> out = new ArrayList<>(n);
            for (int i = 0; i < n; i++) out.add(new Named(blocks.getAtIndex(I32, i), stamps.getAtIndex(I32, i)));
            return out;
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        } finally {
            Reference.reachabilityFence(this);
        }
    }

    // ---- in a world ------------------------------------------------------------------------------------------------

    /** {@link Look#rules}: no neighbour hides any of it. */
    public static final int NEVER_CULL = 1;
    /** {@link Look#rules}: nor a side the stamp does not fill. */
    public static final int OPEN_SIDES = 2;
    /** {@link Look#rules}: when it reaches up or down out of its cell, no neighbour there hides any of it. */
    public static final int OPEN_COLUMN = 4;
    /** {@link Look#rules}: without what is not flush with the cell. */
    public static final int FLUSH_ONLY = 8;

    /**
     * How a stamp is drawn as a world's model.
     *
     * @param flags  {@code CubeWorld.MODEL_*}
     * @param height 1; less squashes it onto the floor, with that much of its side textures and an open top
     * @param uShift added to every u: a whole number changes no texel and can carry a mark to a shader
     */
    public record Look(int rules, int flags, float height, float uShift) {
        public static final Look OPAQUE = new Look(0, 0, 1f, 0f);
    }

    /**
     * A stamp as a world's model, for a block in a state.
     *
     * @param stamp defined as {@code model}; {@link #NONE}: {@code model} as it is, or with a negative one no model
     * @param block negative: only defines the model
     * @param layer the voxel layer that holds {@code value}, as in {@link CubeWorld#bindBlockModel}; negative: every state
     */
    public record Binding(int stamp, int model, Look look, int block, int layer, int value) {
    }

    /** What {@link #bind} did not do whole: the model was cut to the range a world takes, or refused and so not bound. */
    public record Problem(int binding, boolean refused) {
    }

    /** Makes all of these bindings in their order, as one change of the world. */
    public List<Problem> bind(CubeWorld world, List<Binding> bindings) {
        if (bindings.isEmpty()) return List.of();
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment in = arena.allocate((long) BINDING_BYTES * bindings.size(), 4);
            for (int i = 0; i < bindings.size(); i++) {
                Binding b = bindings.get(i);
                long at = (long) BINDING_BYTES * i;
                in.set(I32, at, b.stamp);
                in.set(I32, at + 4, b.model);
                in.set(I32, at + 8, b.block);
                in.set(I32, at + 12, b.layer);
                in.set(I32, at + 16, b.value);
                write(b.look, in, at + 20);
            }
            if (check((int) BIND.invokeExact(set, world.pointer(), in, bindings.size())) == 0) return List.of();
            List<Problem> problems = new ArrayList<>();
            for (int i = 0; i < bindings.size(); i++) {
                int result = in.get(I32, (long) BINDING_BYTES * i + 36);
                if (result != 0) problems.add(new Problem(i, result < 0));
            }
            return problems;
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        } finally {
            Reference.reachabilityFence(this);
        }
    }

    /** The quads {@link #bind} gives a world. */
    public List<ModelQuad> quads(int stamp, Look look) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment how = arena.allocate(16, 4);
            write(look, how, 0);
            int n = check((int) QUADS.invokeExact(set, stamp, how, MemorySegment.NULL, 0, MemorySegment.NULL));
            MemorySegment out = arena.allocate((long) QUAD_BYTES * Math.max(1, n), 4);
            check((int) QUADS.invokeExact(set, stamp, how, out, n, MemorySegment.NULL));
            List<ModelQuad> quads = new ArrayList<>(n);
            for (int i = 0; i < n; i++) {
                MemorySegment q = out.asSlice((long) QUAD_BYTES * i, QUAD_BYTES);
                quads.add(new ModelQuad(q.asSlice(0, 48).toArray(F32), q.asSlice(48, 32).toArray(F32),
                    q.asSlice(80, 12).toArray(F32), Short.toUnsignedInt(q.get(ValueLayout.JAVA_SHORT, 92)),
                    q.get(ValueLayout.JAVA_BYTE, 94), q.get(ValueLayout.JAVA_BYTE, 95)));
            }
            return quads;
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        } finally {
            Reference.reachabilityFence(this);
        }
    }

    private static void write(Look look, MemorySegment to, long at) {
        to.set(I32, at, look.rules);
        to.set(I32, at + 4, look.flags);
        to.set(F32, at + 8, look.height);
        to.set(F32, at + 12, look.uShift);
    }

    /** The side textures of a stamp that is a {@link #cube}. */
    public FaceTexture[] faceTextures(int stamp, boolean alphaTest) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment out = arena.allocate(24, 4);
            check((int) FACE_TEXTURES.invokeExact(set, stamp, alphaTest ? 1 : 0, out));
            FaceTexture[] faces = new FaceTexture[6];
            for (int f = 0; f < 6; f++) {
                faces[f] = new FaceTexture(Short.toUnsignedInt(out.get(ValueLayout.JAVA_SHORT, 4L * f)),
                    out.get(ValueLayout.JAVA_BYTE, 4L * f + 2), out.get(ValueLayout.JAVA_BYTE, 4L * f + 3) != 0);
            }
            return faces;
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        } finally {
            Reference.reachabilityFence(this);
        }
    }

    /** Sets them as the block's ({@link CubeWorld#setBlockFaces}). */
    public void bindFaces(CubeWorld world, int block, int stamp, boolean alphaTest) {
        try {
            check((int) BIND_FACES.invokeExact(set, stamp, alphaTest ? 1 : 0, world.pointer(), block));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        } finally {
            Reference.reachabilityFence(this);
        }
    }

    // ---- straight from a mesh --------------------------------------------------------------------------------------

    /** Whether all of the mesh lies on one upright plane, or on two (a pane, a plant's cross). */
    public static boolean isUpright(ParsedMeshData mesh) {
        if (mesh == null || !mesh.hasGeometry() || mesh.getTriangleCount() == 0) return false;
        API.require();
        try (Arena arena = Arena.ofConfined()) {
            return check((int) IS_UPRIGHT.invokeExact(mesh(arena, mesh))) != 0;
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** An upward surface: its footprint in the cell and its height above the floor, all in {@code [0, 1]}. */
    public record Step(float minX, float minZ, float maxX, float maxZ, float top) {
    }

    /** The mesh's upward surfaces above the cell's floor, a step for each triangle. */
    public static List<Step> steps(ParsedMeshData mesh) {
        API.require();
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment in = mesh(arena, mesh);
            int most = mesh.getTriangleCount();
            MemorySegment out = arena.allocate(F32, 5L * Math.max(1, most));
            int n = check((int) STEPS.invokeExact(in, out, most));
            List<Step> steps = new ArrayList<>(n);
            for (int i = 0; i < n; i++) {
                long at = 5L * i;
                steps.add(new Step(out.getAtIndex(F32, at), out.getAtIndex(F32, at + 1), out.getAtIndex(F32, at + 2),
                    out.getAtIndex(F32, at + 3), out.getAtIndex(F32, at + 4)));
            }
            return steps;
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    // ---- marshalling, shared with DisplayMesh ------------------------------------------------------------------------

    /** An {@code mbs_mesh}. */
    static MemorySegment mesh(Arena arena, ParsedMeshData mesh) {
        if (mesh == null || !mesh.hasGeometry() || mesh.indices() == null) {
            throw new IllegalArgumentException("a mesh without geometry");
        }
        int vertices = mesh.getVertexCount(), triangles = mesh.getTriangleCount();
        boolean uvs = mesh.texCoords() != null && mesh.texCoords().length >= 2 * vertices;
        boolean faces = mesh.triangleToFaceId() != null && mesh.triangleToFaceId().length >= triangles;
        MemorySegment out = arena.allocate(40, 8);
        out.set(ADDR, 0, arena.allocateFrom(F32, mesh.vertices()));
        out.set(ADDR, 8, uvs ? arena.allocateFrom(F32, mesh.texCoords()) : MemorySegment.NULL);
        out.set(ADDR, 16, arena.allocateFrom(I32, mesh.indices()));
        out.set(ADDR, 24, faces ? arena.allocateFrom(I32, mesh.triangleToFaceId()) : MemorySegment.NULL);
        out.set(I32, 32, vertices);
        out.set(I32, 36, 3 * triangles);
        return out;
    }

    /** An {@code mbs_layers} that asks the tile array. */
    static MemorySegment layers(Arena arena, BlockTiles tiles, int block, String state) {
        MemorySegment out = arena.allocate(64, 8);
        out.set(ADDR, 0, tiles.pointer());
        out.set(ADDR, 24, text(arena, state));
        out.set(I32, 32, block);
        return out;
    }

    private static MemorySegment layers(Arena arena, FaceLayers layers) {
        MemorySegment out = arena.allocate(64, 8);
        out.set(ADDR, 8, arena.allocateFrom(I32, layers.authored));
        out.set(ADDR, 16, arena.allocateFrom(I32, layers.layers));
        out.set(I32, 36, layers.authored.length);
        MemorySegment.copy(layers.sides, 0, out, I32, 40, 6);
        return out;
    }

    private static MemorySegment text(Arena arena, String s) {
        return s == null ? MemorySegment.NULL : arena.allocateFrom(s);
    }

    private int call(MethodHandle handle, int stamp) {
        try {
            return check((int) handle.invokeExact(set, stamp));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        } finally {
            Reference.reachabilityFence(this);
        }
    }

    private int call(MethodHandle handle, int a, int b) {
        try {
            return check((int) handle.invokeExact(set, a, b));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        } finally {
            Reference.reachabilityFence(this);
        }
    }

    static int check(int result) {
        if (result >= 0) return result;
        if (result == ERR_ARG) throw new IllegalArgumentException(lastError());
        throw new IllegalStateException(lastError());
    }

    static String lastError() {
        try {
            return NativeApi.text((MemorySegment) LAST_ERROR.invokeExact());
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }
}
