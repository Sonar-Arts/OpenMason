package com.openmason.engine.voxel.stamp;

import com.openmason.engine.format.mesh.ParsedMeshData;
import com.openmason.engine.voxel.stamp.BlockStamps.Binding;
import com.openmason.engine.voxel.stamp.BlockStamps.FaceLayers;
import com.openmason.engine.voxel.stamp.BlockStamps.Look;
import com.openmason.engine.voxel.stamp.BlockStamps.Named;
import com.openmason.engine.voxel.stamp.BlockStamps.Problem;
import com.openmason.engine.voxel.tiles.BlockTiles;
import com.openmason.engine.voxel.world.BlockFlags;
import com.openmason.engine.voxel.world.CubeWorld;
import com.openmason.engine.voxel.world.CubeWorld.ModelQuad;
import org.junit.jupiter.api.BeforeAll;
import org.junit.jupiter.api.Test;

import java.util.Arrays;
import java.util.List;

import static org.junit.jupiter.api.Assertions.assertArrayEquals;
import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertFalse;
import static org.junit.jupiter.api.Assertions.assertThrows;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/** The binding: what goes in and comes out. The rules are tested natively ({@code cenda/tests/stamp_test.cpp}). */
class BlockStampsTest {

    private static final int BLOCK = 5;

    @BeforeAll
    static void library() {
        assumeTrue(BlockStamps.isAvailable());
    }

    /** A box from the cell's floor to {@code top} (0.5: the whole cell); each side is a face of its own id. */
    private static ParsedMeshData box(float top) {
        float l = -0.5f, h = 0.5f, t = top;
        float[] corners = {
            l, t, h, h, t, h, h, t, l, l, t, l, l, l, l, h, l, l, h, l, h, l, l, h,
            h, l, l, l, l, l, l, t, l, h, t, l, l, l, h, h, l, h, h, t, h, l, t, h,
            h, l, h, h, l, l, h, t, l, h, t, h, l, l, l, l, l, h, l, t, h, l, t, l};
        float[] uvs = new float[48];
        int[] indices = new int[36], faces = new int[12];
        for (int side = 0; side < 6; side++) {
            System.arraycopy(new float[] {0, 1, 1, 1, 1, 0, 0, 0}, 0, uvs, side * 8, 8);
            int[] quad = {0, 1, 2, 0, 2, 3};
            for (int i = 0; i < 6; i++) indices[side * 6 + i] = side * 4 + quad[i];
            faces[side * 2] = faces[side * 2 + 1] = 20 + side;
        }
        return new ParsedMeshData(corners, uvs, indices, faces, null);
    }

    @Test
    void layersComeFromTheTileArrayOrTheCaller() {
        BlockStamps stamps = new BlockStamps();
        int slab = stamps.bake(box(0f), new FaceLayers(new int[] {1, 2, 3, 4, 5, 6}, new int[] {20}, new int[] {77}));
        BlockStamps.Geometry geometry = stamps.geometry(slab);
        assertEquals(36, Arrays.stream(geometry.counts()).sum());
        assertEquals(6, geometry.counts()[6 + BlockStamps.TOP], "its top lies inside the cell");
        assertEquals(6, geometry.counts()[BlockStamps.SOUTH]);
        for (int v = 0; v < 36; v++) {
            float[] all = geometry.vertices();
            boolean up = all[v * 9 + 4] == 1f;
            assertEquals(up ? 77f : 2f + (all[v * 9 + 4] == -1f ? 0 : all[v * 9 + 5] == -1f ? 1 : all[v * 9 + 5] == 1f ? 2
                : all[v * 9 + 3] == 1f ? 3 : 4), all[v * 9 + 8]);
        }
        assertEquals(1 << BlockStamps.BOTTOM, stamps.occludes(slab));

        try (BlockTiles tiles = new BlockTiles(1)) {
            tiles.begin();
            int[] layers = new int[6];
            for (int i = 0; i < 6; i++) layers[i] = tiles.layer(tiles.image(new int[] {0xFF000000 | i}, 1, 1));
            tiles.faces(BLOCK, null, layers);
            tiles.faces(BLOCK, "Lit", new int[] {5, 4, 3, 2, 1, 0});
            tiles.commitWithoutTexture();
            int own = stamps.bake(box(0.5f), tiles, BLOCK, null), lit = stamps.bake(box(0.5f), tiles, BLOCK, "Lit");
            for (int side = 0; side < 6; side++) {
                assertEquals(side, stamps.faceTextures(own, false)[side].layer());
                assertEquals(5 - side, stamps.faceTextures(lit, true)[side].layer());
            }
            assertTrue(stamps.faceTextures(lit, true)[0].alphaTest());
        }
    }

    @Test
    void shapesAndNames() {
        BlockStamps stamps = new BlockStamps();
        FaceLayers layers = new FaceLayers(0, 0, 0, 0, 0, 0);
        int slab = stamps.bake(box(0f), layers), cube = stamps.bake(box(0.5f), layers);
        assertEquals(BlockStamps.CUBE, stamps.cube(cube));
        assertEquals(0, stamps.cube(slab));
        int two = stamps.joined(slab, stamps.otherHalf(slab, BlockStamps.TOP));
        assertEquals(BlockStamps.ALL_SIDES, stamps.occludes(two));
        assertEquals(1 << BlockStamps.TOP, stamps.occludes(stamps.flipped(slab)));
        assertEquals(slab, stamps.turned(slab, 4));
        assertFalse(stamps.same(slab, stamps.turned(slab, 1)));
        assertEquals(0, stamps.geometry(stamps.empty()).vertices().length);

        stamps.put(BLOCK, null, slab);
        stamps.put(BLOCK, "größe=2", two);
        stamps.put(BLOCK, "plain", slab);
        assertEquals(List.of("größe=2", "plain"), stamps.states(BLOCK));
        assertEquals(List.of(), stamps.states(6));
        assertEquals(two, stamps.find(BLOCK, "größe=2"));
        assertEquals(BlockStamps.NONE, stamps.find(BLOCK, "none"));
        assertEquals(slab, stamps.get(BLOCK, "none"));
        assertEquals(List.of(new Named(BLOCK, two)), stamps.withState("größe=2"));
        assertEquals(List.of(), stamps.withState("plain"));
        assertThrows(IllegalArgumentException.class, () -> stamps.turned(1000, 1));
        assertThrows(IllegalArgumentException.class, () -> stamps.bake(new ParsedMeshData(null, null, null, null, null), layers));
        assertEquals(4, BlockStamps.cubeFace(BlockStamps.TOP));
        assertEquals(0, BlockStamps.cubeFace(BlockStamps.NORTH));
    }

    @Test
    void whatAWorldGets() {
        BlockStamps stamps = new BlockStamps();
        int slab = stamps.bake(box(0f), new FaceLayers(1, 2, 3, 4, 5, 6));
        ParsedMeshData mesh = box(0.5f);
        mesh.vertices()[1] = Float.NaN;
        int broken = stamps.bake(mesh, new FaceLayers(1, 2, 3, 4, 5, 6));
        List<ModelQuad> quads = stamps.quads(slab, new Look(0, CubeWorld.MODEL_CUTOUT, 0.5f, 64f));
        assertEquals(6, quads.size());
        ModelQuad top = quads.stream().filter(q -> q.normal()[1] == 1f).findFirst().orElseThrow();
        assertEquals(1, top.textureLayer());
        assertEquals(CubeWorld.CULL_NEVER, top.cullFace());
        assertEquals(CubeWorld.MODEL_CUTOUT, top.flags());
        assertEquals(0.25f, top.pos()[1]);
        assertTrue(top.uv()[0] >= 64f);

        short[] flags = new short[BLOCK + 1];
        flags[BLOCK] = (short) (BlockFlags.HOST_GEOMETRY | BlockFlags.TRANSPARENT);
        try (CubeWorld world = CubeWorld.create(-64, 64, 0, null)) {
            world.setBlockTable(flags);
            world.createCube(0, 0, 0, 0);
            world.set(4, 4, 4, BLOCK);
            assertEquals(1, world.meshCube(0, 0, 0, 0).hostCellCount());
            assertEquals(List.of(new Problem(0, true)), stamps.bind(world, List.of(
                new Binding(broken, 1, Look.OPAQUE, BLOCK, -1, 0), new Binding(slab, 2, Look.OPAQUE, -1, -1, 0))));
            assertEquals(1, world.meshCube(0, 0, 0, 0).hostCellCount());
            assertEquals(List.of(), stamps.bind(world, List.of(
                new Binding(BlockStamps.NONE, 2, Look.OPAQUE, BLOCK, -1, 0))));
            assertEquals(0, world.meshCube(0, 0, 0, 0).hostCellCount());
            stamps.bindFaces(world, BLOCK, stamps.bake(box(0.5f), new FaceLayers(1, 2, 3, 4, 5, 6)), false);
        }
    }

    @Test
    void straightFromAMesh() {
        List<BlockStamps.Step> steps = BlockStamps.steps(box(0f));
        assertEquals(List.of(new BlockStamps.Step(0f, 0f, 1f, 1f, 0.5f), new BlockStamps.Step(0f, 0f, 1f, 1f, 0.5f)), steps);
        assertFalse(BlockStamps.isUpright(box(0f)));
        assertFalse(BlockStamps.isUpright(null));
        float[] pane = {0, 0, -1, 0, 0, 1, 0, 1, 1};
        assertTrue(BlockStamps.isUpright(new ParsedMeshData(pane, null, new int[] {0, 1, 2}, null, null)));
        assertArrayEquals(new int[] {4, 5, 0, 1, 3, 2},
            java.util.stream.IntStream.range(0, 6).map(BlockStamps::cubeFace).toArray());
    }
}
