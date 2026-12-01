package com.openmason.engine.rig;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;

/**
 * Per-vertex one-rings for normals that follow the skinned surface (rig.h {@code cr_skin_normal_rings}, ABI 3
 * addition, OpenMason #180; read by {@link com.openmason.engine.rendering.model.draw.ModelNormalGlsl}). Skinning a
 * rest normal by the vertex's blended matrix is wrong where weights change steeply between joints that have turned
 * far apart; the shader instead skins the vertex's ring neighbours too and turns the authored normal by the rotation
 * from the ring's rest normal to its posed one.
 * <ul>
 *   <li>{@code ranges}: 2 x uint32 per vertex, {@code (offset into data, neighbours | triangles << 8)}; an empty
 *       ring (0) = the patch moves with one blended matrix (its inverse transpose is exact).</li>
 *   <li>{@code data}: at the offset, the neighbours' vertex indices, then one {@code (a | b << 16)} per incident
 *       triangle - local indices of its other two corners in winding order.</li>
 * </ul>
 * Java holds the unsigned values in signed arrays.
 */
public record SkinNormalRings(int[] ranges, int[] data) {

    /** True when at least one vertex has a ring (else the shader never needs them). */
    public boolean any() {
        return data.length > 0;
    }

    public int vertexCount() {
        return ranges.length / 2;
    }

    /**
     * The rings of a mesh as drawn: rest {@code positions} (3 per vertex), triangle {@code indices} and its packed
     * skin (null = unskinned, every ring empty).
     */
    public static SkinNormalRings build(float[] positions, int[] indices, PackedSkin skin) {
        int n = positions.length / 3;
        if (skin != null && skin.vertexCount() != n) {
            throw new IllegalArgumentException("skin has " + skin.vertexCount() + " vertices, mesh " + n);
        }
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment p = arena.allocateFrom(ValueLayout.JAVA_FLOAT, positions.length == 0 ? new float[3] : positions);
            MemorySegment idx = arena.allocateFrom(ValueLayout.JAVA_INT, indices.length == 0 ? new int[1] : indices);
            MemorySegment r = skin == null ? MemorySegment.NULL : arena.allocateFrom(ValueLayout.JAVA_INT, skin.ranges());
            MemorySegment inf = skin == null ? MemorySegment.NULL
                : arena.allocateFrom(ValueLayout.JAVA_SHORT, skin.influences().length == 0 ? new short[2] : skin.influences());
            int influences = skin == null ? 0 : skin.influenceCount();
            int size = (int) CendaRig.SKIN_NORMAL_RINGS_SIZE.invokeExact(p, n, idx, indices.length, r, inf, influences);
            if (size < 0) throw new IllegalArgumentException("cr_skin_normal_rings_size: " + CendaRig.lastError());
            MemorySegment outRanges = arena.allocate(ValueLayout.JAVA_INT, 2L * Math.max(1, n));
            MemorySegment outData = arena.allocate(ValueLayout.JAVA_INT, Math.max(1, size));
            int rc = (int) CendaRig.SKIN_NORMAL_RINGS.invokeExact(p, n, idx, indices.length, r, inf, influences, size,
                outRanges, outData);
            if (rc != CendaRig.OK) throw new IllegalArgumentException("cr_skin_normal_rings: " + CendaRig.lastError());
            return new SkinNormalRings(outRanges.asSlice(0, 8L * n).toArray(ValueLayout.JAVA_INT),
                outData.asSlice(0, 4L * size).toArray(ValueLayout.JAVA_INT));
        } catch (RuntimeException e) {
            throw e;
        } catch (Throwable t) {
            throw CendaRig.rethrow(t);
        }
    }
}
