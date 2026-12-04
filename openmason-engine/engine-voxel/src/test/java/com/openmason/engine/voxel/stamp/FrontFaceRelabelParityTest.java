package com.openmason.engine.voxel.stamp;

import com.openmason.engine.format.mesh.ParsedFaceMapping;
import com.openmason.engine.format.omo.CendaOmo;
import com.openmason.engine.format.omo.OMOReader;
import com.openmason.engine.voxel.IBlockType;
import com.openmason.engine.voxel.ILayerIndexProvider;
import com.openmason.engine.voxel.ITextureCoordProvider;
import com.openmason.engine.voxel.stamp.StampMeshProcessor.FaceStamp;
import com.openmason.engine.voxel.stamp.render.StampFaceConventions;
import org.junit.jupiter.api.Test;

import java.io.IOException;
import java.io.InputStream;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.HashMap;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.function.IntUnaryOperator;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertNotNull;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/**
 * The -Z front face numbering (OMO 1.10, 2026-12-04) proved on a real asset: a cube block with a different material
 * on every side (the frozen Stonebreak workbench) shows the same material on every world side through the stamp path
 * BEFORE (its pre-1.10 model + the old numbering, frozen below) and AFTER (the same model relabelled on disk by
 * {@code relabel_front_face_ids.py} - ids 0 and 1 swapped, version 1.10 - + the new {@link StampFaceConventions}).
 * The relabel and the convention change cancel exactly.
 *
 * <p>Side lookup = the game's: a flush face's layer is the material mapped to the face id the convention names for
 * the side ({@code mmsToAtlasName} then {@code atlasNameToGmr}); each stamp layer here IS that material id.
 */
class FrontFaceRelabelParityTest {

    /** The pre-1.10 model.omo of the workbench, frozen before the relabel (not a .omo, so the tool skips it). */
    private static final String BEFORE = "/stamp/SB_Workbench-model-pre-1.10.omo.frozen";
    /** The relabelled fixture (test-fixtures is migrated on disk with the tool). */
    private static final Path AFTER_SBO = Path.of("").toAbsolutePath().getParent().getParent()
            .resolve("test-fixtures/stonebreak/resources/sbo/blocks/SB_Workbench.sbo");

    /** The old numbering, frozen: atlas side name -> face id (0 = +Z south, 1 = -Z north). */
    private static int oldAtlasNameToGmr(String side) {
        return switch (side) {
            case "south" -> 0;
            case "north" -> 1;
            case "west" -> 2;
            case "east" -> 3;
            case "top" -> 4;
            case "bottom" -> 5;
            default -> -1;
        };
    }

    private record Block() implements IBlockType {
        @Override public int getId() { return 58; }
        @Override public String getName() { return "Workbench"; }
        @Override public boolean isSolid() { return true; }
        @Override public boolean isBreakable() { return true; }
        @Override public boolean isTransparent() { return false; }
        @Override public boolean isAir() { return false; }
    }

    /** A model read through the engine reader: its mesh and face id -> material id. */
    private record Model(String version, com.openmason.engine.format.mesh.ParsedMeshData mesh,
                         Map<Integer, Integer> materialOfFace) {
    }

    private static Model read(byte[] omo) throws IOException {
        OMOReader.ReadResult r = new OMOReader().read(omo);
        Map<Integer, Integer> byFace = new HashMap<>();
        for (ParsedFaceMapping m : r.faceMappings()) {
            byFace.put(m.faceId(), m.materialId());
        }
        return new Model(r.document().version(), r.meshData(), byFace);
    }

    /** Per MMS face, the layer (= material id) its flush stamp geometry carries; -1 when the side has none. */
    private static int[] materialPerSide(Model model, IntUnaryOperator faceIdOfMmsSide) {
        ILayerIndexProvider bySide = (block, mmsFace) ->
                model.materialOfFace().getOrDefault(faceIdOfMmsSide.applyAsInt(mmsFace), -1);
        ITextureCoordProvider uv = (block, face) -> new float[]{0f, 0f, 1f, 1f};
        StampMeshProcessor processor = new StampMeshProcessor();
        assertTrue(processor.process(new Block(), BlockModelSource.of(model.mesh()), uv, bySide));
        StampMeshProcessor.BlockStamp stamp = processor.getBlockStamp(new Block());
        int[] out = new int[StampFaceConventions.FACE_COUNT];
        for (int side = 0; side < out.length; side++) {
            FaceStamp f = stamp.faces()[side];
            assertTrue(f.vertexCount() > 0, "side " + side + " has flush geometry");
            out[side] = Math.round(f.layers()[0]);
            for (float layer : f.layers()) {
                assertEquals(out[side], layer, 0f, "one material per side");
            }
        }
        return out;
    }

    /** Per MMS face, the material the AUTHOR painted on that side: the mapping of the triangles lying there. */
    private static int[] paintedPerSide(Model model) {
        float[] v = model.mesh().vertices();
        int[] idx = model.mesh().indices();
        int[] triFace = model.mesh().triangleToFaceId();
        int[] out = new int[StampFaceConventions.FACE_COUNT];
        java.util.Arrays.fill(out, -1);
        for (int t = 0; t < idx.length / 3; t++) {
            float[] n = normal(v, idx[t * 3], idx[t * 3 + 1], idx[t * 3 + 2]);
            int axis = Math.abs(n[0]) > Math.abs(n[1]) ? (Math.abs(n[0]) > Math.abs(n[2]) ? 0 : 2)
                    : (Math.abs(n[1]) > Math.abs(n[2]) ? 1 : 2);
            int side = StampFaceConventions.mmsFaceForAxis(axis, n[axis] > 0);
            int material = model.materialOfFace().get(triFace[t]);
            assertTrue(out[side] == -1 || out[side] == material, "one painted material per side");
            out[side] = material;
        }
        return out;
    }

    private static float[] normal(float[] v, int a, int b, int c) {
        float ux = v[b * 3] - v[a * 3], uy = v[b * 3 + 1] - v[a * 3 + 1], uz = v[b * 3 + 2] - v[a * 3 + 2];
        float wx = v[c * 3] - v[a * 3], wy = v[c * 3 + 1] - v[a * 3 + 1], wz = v[c * 3 + 2] - v[a * 3 + 2];
        return new float[]{uy * wz - uz * wy, uz * wx - ux * wz, ux * wy - uy * wx};
    }

    private static byte[] entry(Path zip, String name) throws IOException {
        try (ZipInputStream in = new ZipInputStream(Files.newInputStream(zip))) {
            ZipEntry e;
            while ((e = in.getNextEntry()) != null) {
                if (e.getName().equals(name)) return in.readAllBytes();
            }
        }
        throw new IOException(name + " not in " + zip);
    }

    @Test
    void theRelabelAndTheNewNumberingShowTheSameMaterialOnEverySide() throws IOException {
        assumeTrue(CendaOmo.isAvailable(), () -> "native model module: " + CendaOmo.unavailableReason());
        byte[] beforeBytes;
        try (InputStream in = getClass().getResourceAsStream(BEFORE)) {
            assertNotNull(in, BEFORE);
            beforeBytes = in.readAllBytes();
        }
        Model before = read(beforeBytes);
        Model after = read(entry(AFTER_SBO, "model.omo"));
        assertTrue(CendaOmo.compareVersions(before.version(), "1.10") < 0, "frozen model is pre-1.10: " + before.version());
        assertEquals("1.10", after.version(), "the fixture is migrated on disk");

        int[] old = materialPerSide(before,
                mms -> oldAtlasNameToGmr(StampFaceConventions.mmsToAtlasName(mms)));
        int[] now = materialPerSide(after,
                mms -> StampFaceConventions.atlasNameToGmr(StampFaceConventions.mmsToAtlasName(mms)));

        Set<Integer> distinct = new HashSet<>();
        for (int side = 0; side < old.length; side++) {
            assertEquals(old[side], now[side], "side " + StampFaceConventions.mmsToAtlasName(side));
            distinct.add(now[side]);
        }
        assertEquals(6, distinct.size(), "the fixture paints every side differently: " + List.of(distinct));
        // And it is the side the author painted, on both numberings.
        assertEquals(List.of(boxed(paintedPerSide(before))), List.of(boxed(old)));
        assertEquals(List.of(boxed(paintedPerSide(after))), List.of(boxed(now)));
    }

    @Test
    void theOldNumberingOnTheRelabelledFileWouldSwapNorthAndSouth() throws IOException {
        assumeTrue(CendaOmo.isAvailable(), () -> "native model module: " + CendaOmo.unavailableReason());
        Model after = read(entry(AFTER_SBO, "model.omo"));
        int[] now = materialPerSide(after,
                mms -> StampFaceConventions.atlasNameToGmr(StampFaceConventions.mmsToAtlasName(mms)));
        int[] wrong = materialPerSide(after,
                mms -> oldAtlasNameToGmr(StampFaceConventions.mmsToAtlasName(mms)));
        assertEquals(now[StampFaceConventions.MMS_NORTH], wrong[StampFaceConventions.MMS_SOUTH]);
        assertEquals(now[StampFaceConventions.MMS_SOUTH], wrong[StampFaceConventions.MMS_NORTH]);
        assertTrue(now[StampFaceConventions.MMS_NORTH] != now[StampFaceConventions.MMS_SOUTH]);
    }

    private static Integer[] boxed(int[] a) {
        Integer[] out = new Integer[a.length];
        for (int i = 0; i < a.length; i++) out[i] = a[i];
        return out;
    }
}
