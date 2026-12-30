package com.openmason.engine.voxel.stamp;

import com.openmason.engine.cenda.NativeApi;
import com.openmason.engine.format.mesh.ParsedMeshData;
import com.openmason.engine.rendering.CendaRender;
import com.openmason.engine.voxel.tiles.BlockTiles;

import java.lang.foreign.Arena;
import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.MemorySegment;
import java.lang.invoke.MethodHandle;

/**
 * A mesh that shows one block outside the world: a drop, the hand, an icon (native: {@code mbs_display_*} in
 * {@code mason/stamp.h}). Vertices are position, u, v and texture-array layer at attributes 0, 1 and 4; the size is one
 * block. GL thread.
 */
public final class DisplayMesh implements AutoCloseable {

    private static final int ONE_LAYER = 1;

    private static final MethodHandle MODEL = BlockStamps.API.function("mbs_display_model",
        FunctionDescriptor.of(BlockStamps.ADDR, BlockStamps.ADDR, BlockStamps.ADDR, BlockStamps.I32));
    private static final MethodHandle CUBE = BlockStamps.API.function("mbs_display_cube",
        FunctionDescriptor.of(BlockStamps.ADDR, BlockStamps.ADDR));
    private static final MethodHandle DRAW = BlockStamps.API.function("mbs_display_draw",
        FunctionDescriptor.of(BlockStamps.I32, BlockStamps.ADDR));
    private static final MethodHandle DESTROY = BlockStamps.API.function("mbs_display_destroy",
        FunctionDescriptor.ofVoid(BlockStamps.ADDR));

    private MemorySegment mesh;

    private DisplayMesh(MemorySegment mesh) {
        if (mesh.equals(MemorySegment.NULL)) throw new IllegalStateException(BlockStamps.lastError());
        this.mesh = mesh;
    }

    /**
     * A block's model, scaled to fit one block, with the layers it has in the world.
     *
     * @param oneLayer all of it has the layer of the block's top
     */
    public static DisplayMesh model(ParsedMeshData model, BlockTiles tiles, int block, boolean oneLayer) {
        BlockStamps.API.require();
        CendaRender.requireGl();
        try (Arena arena = Arena.ofConfined()) {
            return new DisplayMesh((MemorySegment) MODEL.invokeExact(BlockStamps.mesh(arena, model),
                BlockStamps.layers(arena, tiles, block, null), oneLayer ? ONE_LAYER : 0));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** A cube with the layers {@code tiles} holds for the block's sides. */
    public static DisplayMesh cube(BlockTiles tiles, int block) {
        BlockStamps.API.require();
        CendaRender.requireGl();
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment layers = arena.allocate(BlockStamps.I32, 6);
            for (int side = 0; side < 6; side++) layers.setAtIndex(BlockStamps.I32, side, tiles.layerOf(block, null, side));
            return new DisplayMesh((MemorySegment) CUBE.invokeExact(layers));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** Draws it with the current program; no vertex array is bound afterwards. */
    public void draw() {
        if (mesh == null) throw new IllegalStateException("closed");
        try {
            BlockStamps.check((int) DRAW.invokeExact(mesh));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    @Override
    public void close() {
        if (mesh == null) return;
        try {
            DESTROY.invokeExact(mesh);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
        mesh = null;
    }
}
