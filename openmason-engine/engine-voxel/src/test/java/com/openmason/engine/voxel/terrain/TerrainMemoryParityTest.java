package com.openmason.engine.voxel.terrain;

import com.openmason.engine.voxel.mms.mmsCore.MmsVertexFormat;
import com.openmason.engine.voxel.terrain.frozen.MmsArenaSim;
import com.openmason.engine.vram.VramArenaPolicy;
import com.openmason.engine.vram.VramPolicy;
import org.junit.jupiter.api.Test;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.util.ArrayList;
import java.util.List;
import java.util.Random;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertTrue;

/**
 * A native region's memory, step for step against the Java arenas it replaced ({@link MmsArenaSim}): over the same
 * uploads, frees and trims it holds the same bytes, has copied the same bytes and has every mesh at the same place.
 * No GL.
 */
class TerrainMemoryParityTest {

    private record Placed(TerrainMeshes.Mesh mesh, MmsArenaSim.Handle old) {
    }

    @Test
    void everyStepHoldsWhatTheOldArenaHeld() {
        int growths = live(MmsVertexFormat.QUAD16, VramPolicy.Pool.CUBE_MESH, 6000, 1);
        assertTrue(growths > 0, "the large run must grow its arena");
        live(MmsVertexFormat.QUAD16, VramPolicy.Pool.CUBE_MESH, 300, 2);
        live(MmsVertexFormat.WATERQUAD16, VramPolicy.Pool.CUBE_WATER, 900, 3);
        live(MmsVertexFormat.LODQUAD16, VramPolicy.Pool.LOD_TERRAIN, 2500, 4);
        live(MmsVertexFormat.LODQUAD16, VramPolicy.Pool.LOD_WATER, 40, 5);
        live(MmsVertexFormat.COMPACT20, VramPolicy.Pool.CUBE_STAMP, 1200, 6);
        live(MmsVertexFormat.COMPACT20, VramPolicy.Pool.LOD_TERRAIN, 200, 7);
    }

    /** One region's life in sparse buffers, one in buffers that grow by copying: meshes of up to {@code largest} quads. */
    private static int live(MmsVertexFormat format, VramPolicy.Pool pool, int largest, long seed) {
        return live(format, pool, largest, seed, true) + live(format, pool, largest, seed, false);
    }

    private static int live(MmsVertexFormat format, VramPolicy.Pool pool, int largest, long seed, boolean sparse) {
        Random random = new Random(seed);
        VramArenaPolicy policy = VramPolicy.arena(pool);
        MmsArenaSim old = new MmsArenaSim(policy, format.stride(), format.indexStride(), sparse, 65536);
        try (MasonTerrain terrain = MasonTerrain.dry(sparse); TerrainMeshes meshes = terrain.createMeshes(format, pool);
             Arena arena = Arena.ofConfined()) {
            MemorySegment data = arena.allocate(largest * 4L * format.stride());
            MemorySegment indices = arena.allocate(largest * 6L * 2);
            List<Placed> live = new ArrayList<>();
            for (int step = 0; step < 3000; step++) {
                // Fill, then churn, then empty out (but for one mesh: an empty region is freed as a whole).
                double add = step < 1000 ? 0.8 : step < 2000 ? 0.5 : 0.1;
                if (live.size() < 2 || random.nextDouble() < add) {
                    int quads = 1 + random.nextInt(largest);
                    int count = format.pulled() ? 0 : quads * 6;
                    live.add(new Placed(meshes.add(0, 0, 0, 0, 0, 0, data, quads * 4, indices, count),
                        old.upload(quads * 4, count)));
                } else {
                    Placed gone = live.remove(random.nextInt(live.size()));
                    gone.mesh.close();
                    old.free(gone.old);
                }
                if (step % 3 == 0) {
                    meshes.trim();
                    old.maybeTrim();
                }
                TerrainMeshes.Stats now = meshes.stats();
                MmsArenaSim.Report then = old.report();
                String at = format + " " + pool + (sparse ? " sparse" : " copied") + ", step " + step;
                assertEquals(then.reservedBytes(), now.bytes(), at);
                assertEquals(then.usedBytes(), now.usedBytes(), at);
                assertEquals(then.bytesCopied(), now.copiedBytes(), at);
                assertEquals(live.size(), now.meshes(), at);
                if (step % 50 == 0) {
                    for (Placed p : live) {
                        assertEquals(p.old.vertexOffset(), p.mesh.info()[0], at);
                        assertEquals(p.old.indexOffset(), p.mesh.info()[1], at);
                    }
                }
            }
            return old.report().growEvents();
        }
    }
}
