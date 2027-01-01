package com.openmason.engine.voxel.stamp;

import com.openmason.engine.cenda.NativeApi;
import com.openmason.engine.format.mesh.ParsedMeshData;
import com.openmason.engine.voxel.abi.StampAbi;
import com.openmason.engine.voxel.abi.StampAbi.mbs_binding;
import com.openmason.engine.voxel.abi.StampAbi.mbs_layers;
import com.openmason.engine.voxel.abi.StampAbi.mbs_look;
import com.openmason.engine.voxel.abi.StampAbi.mbs_mesh;
import com.openmason.engine.voxel.abi.StampAbi.mbs_step;
import com.openmason.engine.voxel.abi.StampAbi.mbs_vertex;
import com.openmason.engine.voxel.abi.VoxelWorldAbi.cv_face_tex;
import com.openmason.engine.voxel.abi.VoxelWorldAbi.cv_model_quad;
import com.openmason.engine.voxel.tiles.BlockTiles;
import com.openmason.engine.voxel.world.CubeWorld;
import com.openmason.engine.voxel.world.CubeWorld.FaceTexture;
import com.openmason.engine.voxel.world.CubeWorld.ModelQuad;

import java.lang.foreign.AddressLayout;
import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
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
    private static final int BUCKETS = 48, VERTEX_FLOATS = 9;

    static final NativeApi API = StampAbi.API;

    private static final Cleaner CLEANER = Cleaner.create();

    private final MemorySegment set;

    public BlockStamps() {
        API.require();
        set = StampAbi.mbs_create();
        if (set.equals(MemorySegment.NULL)) throw new IllegalStateException(lastError());
        MemorySegment mine = set;
        CLEANER.register(this, () -> destroy(mine));
    }

    private static void destroy(MemorySegment set) {
        StampAbi.mbs_destroy(set);
    }

    /** Whether the native library is there and fits. */
    public static boolean isAvailable() {
        return API.available();
    }

    /** The cube face id (OMO 1.10: 0 front -Z, 1 back, 2 -X, 3 +X, 4 top, 5 bottom) of a side. */
    public static int cubeFace(int side) {
        API.require();
        return check(StampAbi.mbs_cube_face(side));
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
            return check(StampAbi.mbs_bake(set, mesh, layers));
        } finally {
            Reference.reachabilityFence(this);
        }
    }

    /** One that draws nothing and hides nothing. */
    public int empty() {
        try {
            return check(StampAbi.mbs_empty(set));
        } finally {
            Reference.reachabilityFence(this);
        }
    }

    /** Turned quarter turns about +Y, one taking south to east; the stamp itself for none. */
    public int turned(int stamp, int quarterTurns) {
        return call(StampAbi::mbs_turn, stamp, quarterTurns);
    }

    /** Turned top to bottom, for a shape that can hang. */
    public int flipped(int stamp) {
        return call(StampAbi::mbs_flip, stamp);
    }

    /** One that fills half of its cell, in the half at {@code side}; its texture goes on there instead of repeating. */
    public int otherHalf(int stamp, int side) {
        return call(StampAbi::mbs_other_half, stamp, side);
    }

    /** Two halves in one cell, without the two faces that touch. */
    public int joined(int half, int other) {
        return call(StampAbi::mbs_join, half, other);
    }

    /** Whether two have the same faces, layers included. */
    public boolean same(int a, int b) {
        return call(StampAbi::mbs_same, a, b) != 0;
    }

    /** The sides (bit = side) whose plane the stamp fills, so that it hides the neighbour's face there. */
    public int occludes(int stamp) {
        return call(StampAbi::mbs_occludes, stamp);
    }

    /** {@link #CUBE} or {@link #CUBE_WITH_RELIEF} when the stamp is a plain unit cube, a layer a side; else 0. */
    public int cube(int stamp) {
        return call(StampAbi::mbs_cube, stamp);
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
            int n = check(StampAbi.mbs_vertices(set, stamp, counts, MemorySegment.NULL, 0));
            MemorySegment out = mbs_vertex.allocate(arena, Math.max(1, n));
            check(StampAbi.mbs_vertices(set, stamp, counts, out, n));
            float[] vertices = new float[(int) ((long) n * VERTEX_FLOATS)];
            for (int i = 0; i < n; i++) {
                long at = mbs_vertex.BYTES * i;
                int base = i * VERTEX_FLOATS;
                for (int j = 0; j < 3; j++) vertices[base + j] = mbs_vertex.get_position(out, at, j);
                for (int j = 0; j < 3; j++) vertices[base + 3 + j] = mbs_vertex.get_normal(out, at, j);
                vertices[base + 6] = mbs_vertex.get_uv(out, at, 0);
                vertices[base + 7] = mbs_vertex.get_uv(out, at, 1);
                vertices[base + 8] = mbs_vertex.get_layer(out, at);
            }
            return new Geometry(counts.toArray(I32), vertices);
        } finally {
            Reference.reachabilityFence(this);
        }
    }

    // ---- names -----------------------------------------------------------------------------------------------------

    /** Names a block's stamp in a state; {@code state} null is the block without one. */
    public void put(int block, String state, int stamp) {
        try (Arena arena = Arena.ofConfined()) {
            check(StampAbi.mbs_put(set, block, text(arena, state), stamp));
        } finally {
            Reference.reachabilityFence(this);
        }
    }

    /** The stamp a block has under exactly that name, or {@link #NONE}. */
    public int find(int block, String state) {
        try (Arena arena = Arena.ofConfined()) {
            int stamp = StampAbi.mbs_find(set, block, text(arena, state));
            return stamp == NONE ? NONE : check(stamp);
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
            int bytes = check(StampAbi.mbs_states(set, block, MemorySegment.NULL, 0));
            MemorySegment out = arena.allocate(Math.max(1, bytes));
            check(StampAbi.mbs_states(set, block, out, bytes));
            List<String> names = new ArrayList<>();
            for (long at = 0; at < bytes; ) {
                String name = out.getString(at);
                names.add(name);
                at += name.getBytes(java.nio.charset.StandardCharsets.UTF_8).length + 1;
            }
            return names;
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
            int n = check(StampAbi.mbs_with_state(set, name, MemorySegment.NULL, MemorySegment.NULL, 0));
            if (n == 0) return List.of();
            MemorySegment blocks = arena.allocate(I32, n), stamps = arena.allocate(I32, n);
            check(StampAbi.mbs_with_state(set, name, blocks, stamps, n));
            List<Named> out = new ArrayList<>(n);
            for (int i = 0; i < n; i++) out.add(new Named(blocks.getAtIndex(I32, i), stamps.getAtIndex(I32, i)));
            return out;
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
            MemorySegment in = mbs_binding.allocate(arena, bindings.size());
            for (int i = 0; i < bindings.size(); i++) {
                Binding b = bindings.get(i);
                long at = mbs_binding.BYTES * i;
                mbs_binding.set_stamp(in, at, b.stamp);
                mbs_binding.set_model(in, at, b.model);
                mbs_binding.set_block(in, at, b.block);
                mbs_binding.set_state_layer(in, at, b.layer);
                mbs_binding.set_state_value(in, at, b.value);
                write(b.look, in, at + mbs_binding.look);
            }
            if (check(StampAbi.mbs_bind(set, world.pointer(), in, bindings.size())) == 0) return List.of();
            List<Problem> problems = new ArrayList<>();
            for (int i = 0; i < bindings.size(); i++) {
                int result = mbs_binding.get_result(in, mbs_binding.BYTES * i);
                if (result != 0) problems.add(new Problem(i, result < 0));
            }
            return problems;
        } finally {
            Reference.reachabilityFence(this);
        }
    }

    /** The quads {@link #bind} gives a world. */
    public List<ModelQuad> quads(int stamp, Look look) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment how = mbs_look.allocate(arena);
            write(look, how, 0);
            int n = check(StampAbi.mbs_quads(set, stamp, how, MemorySegment.NULL, 0, MemorySegment.NULL));
            MemorySegment out = cv_model_quad.allocate(arena, Math.max(1, n));
            check(StampAbi.mbs_quads(set, stamp, how, out, n, MemorySegment.NULL));
            List<ModelQuad> quads = new ArrayList<>(n);
            for (int i = 0; i < n; i++) {
                long at = cv_model_quad.BYTES * i;
                float[] pos = new float[12];
                float[] uv = new float[8];
                float[] normal = new float[3];
                for (int j = 0; j < pos.length; j++) pos[j] = cv_model_quad.get_pos(out, at, j);
                for (int j = 0; j < uv.length; j++) uv[j] = cv_model_quad.get_uv(out, at, j);
                for (int j = 0; j < normal.length; j++) normal[j] = cv_model_quad.get_normal(out, at, j);
                quads.add(new ModelQuad(pos, uv, normal,
                    Short.toUnsignedInt((short) cv_model_quad.get_texture_layer(out, at)),
                    cv_model_quad.get_cull_face(out, at), cv_model_quad.get_flags(out, at)));
            }
            return quads;
        } finally {
            Reference.reachabilityFence(this);
        }
    }

    private static void write(Look look, MemorySegment to, long at) {
        mbs_look.set_rules(to, at, look.rules);
        mbs_look.set_flags(to, at, look.flags);
        mbs_look.set_height(to, at, look.height);
        mbs_look.set_u_shift(to, at, look.uShift);
    }

    /** The side textures of a stamp that is a {@link #cube}. */
    public FaceTexture[] faceTextures(int stamp, boolean alphaTest) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment out = cv_face_tex.allocate(arena, 6);
            check(StampAbi.mbs_face_textures(set, stamp, alphaTest ? 1 : 0, out));
            FaceTexture[] faces = new FaceTexture[6];
            for (int f = 0; f < 6; f++) {
                long at = cv_face_tex.BYTES * f;
                faces[f] = new FaceTexture(Short.toUnsignedInt((short) cv_face_tex.get_layer(out, at)),
                    cv_face_tex.get_orientation(out, at), cv_face_tex.get_flags(out, at) != 0);
            }
            return faces;
        } finally {
            Reference.reachabilityFence(this);
        }
    }

    /** Sets them as the block's ({@link CubeWorld#setBlockFaces}). */
    public void bindFaces(CubeWorld world, int block, int stamp, boolean alphaTest) {
        try {
            check(StampAbi.mbs_bind_faces(set, stamp, alphaTest ? 1 : 0, world.pointer(), block));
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
            return check(StampAbi.mbs_is_upright(mesh(arena, mesh))) != 0;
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
            MemorySegment out = mbs_step.allocate(arena, Math.max(1, most));
            int n = check(StampAbi.mbs_steps(in, out, most));
            List<Step> steps = new ArrayList<>(n);
            for (int i = 0; i < n; i++) {
                long at = mbs_step.BYTES * i;
                steps.add(new Step(mbs_step.get_min_x(out, at), mbs_step.get_min_z(out, at),
                    mbs_step.get_max_x(out, at), mbs_step.get_max_z(out, at), mbs_step.get_top(out, at)));
            }
            return steps;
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
        MemorySegment out = mbs_mesh.allocate(arena);
        mbs_mesh.set_positions(out, arena.allocateFrom(F32, mesh.vertices()));
        mbs_mesh.set_uvs(out, uvs ? arena.allocateFrom(F32, mesh.texCoords()) : MemorySegment.NULL);
        mbs_mesh.set_indices(out, arena.allocateFrom(I32, mesh.indices()));
        mbs_mesh.set_triangle_faces(out, faces ? arena.allocateFrom(I32, mesh.triangleToFaceId()) : MemorySegment.NULL);
        mbs_mesh.set_vertex_count(out, vertices);
        mbs_mesh.set_index_count(out, 3 * triangles);
        return out;
    }

    /** An {@code mbs_layers} that asks the tile array. */
    static MemorySegment layers(Arena arena, BlockTiles tiles, int block, String state) {
        MemorySegment out = mbs_layers.allocate(arena);
        mbs_layers.set_tiles(out, tiles.pointer());
        mbs_layers.set_state(out, text(arena, state));
        mbs_layers.set_block(out, block);
        return out;
    }

    private static MemorySegment layers(Arena arena, FaceLayers layers) {
        MemorySegment out = mbs_layers.allocate(arena);
        mbs_layers.set_authored(out, arena.allocateFrom(I32, layers.authored));
        mbs_layers.set_authored_layers(out, arena.allocateFrom(I32, layers.layers));
        mbs_layers.set_authored_count(out, layers.authored.length);
        for (int i = 0; i < layers.sides.length; i++) mbs_layers.set_sides(out, i, layers.sides[i]);
        return out;
    }

    private static MemorySegment text(Arena arena, String s) {
        return s == null ? MemorySegment.NULL : arena.allocateFrom(s);
    }

    @FunctionalInterface
    private interface OfStamp {
        int call(MemorySegment set, int stamp);
    }

    @FunctionalInterface
    private interface OfTwo {
        int call(MemorySegment set, int a, int b);
    }

    private int call(OfStamp function, int stamp) {
        try {
            return check(function.call(set, stamp));
        } finally {
            Reference.reachabilityFence(this);
        }
    }

    private int call(OfTwo function, int a, int b) {
        try {
            return check(function.call(set, a, b));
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
        return NativeApi.text(StampAbi.mbs_last_error());
    }
}
