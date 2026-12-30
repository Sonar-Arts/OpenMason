package com.openmason.engine.rendering.sprite;

import com.openmason.engine.entity.model.EntityFace;
import com.openmason.engine.entity.model.EntityGeometry;
import com.openmason.engine.entity.model.EntityModelLoader;
import com.openmason.engine.entity.model.MaterialImage;
import com.openmason.engine.format.omo.OMOFormat;
import com.openmason.engine.format.omo.OMOReader;
import com.openmason.engine.format.omo.OmoDocument;
import org.junit.jupiter.api.BeforeEach;
import org.junit.jupiter.api.Test;

import java.awt.image.BufferedImage;
import java.util.HashSet;
import java.util.List;
import java.util.Set;

import static org.junit.jupiter.api.Assertions.assertArrayEquals;
import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertFalse;
import static org.junit.jupiter.api.Assertions.assertNull;
import static org.junit.jupiter.api.Assertions.assertThrows;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/**
 * The native sprite mesher binding ({@code co_sprite_mesh_*}) and the sprite mesh OMO: the item layout, merge
 * vs per-pixel quads, and a round trip through {@link OmoDocument} / {@link OMOReader} /
 * {@link EntityModelLoader#buildGeometry}. Native-gated: skipped when the Cenda library is unavailable.
 */
class SpriteMesherTest {

    private static final int O = 0xFF8844CC;
    private static final int T = 0x00000000;

    @BeforeEach
    void requireNative() {
        assumeTrue(SpriteMesher.isAvailable(), () -> "native sprite mesher: " + SpriteMesher.unavailableReason());
    }

    /** A 4 x 3 sprite: an L with a transparent pixel at the top right, and a faint pixel below the threshold. */
    private static int[] lSprite() {
        return new int[]{
            O, T, T, 0x05FFFFFF,
            O, T, T, T,
            O, O, O, T};
    }

    @Test
    void emptySpriteGivesNoQuads() {
        SpriteMesh mesh = SpriteMesher.mesh(new int[]{T, T, T, T}, 2, 2, SpriteMesher.Params.voxelCompatible());
        assertTrue(mesh.isEmpty());
        assertEquals(0, mesh.vertexCount());
        assertEquals(0, mesh.opaquePixels());
        assertArrayEquals(new float[3], mesh.boundsMin());
    }

    @Test
    void singlePixelIsAClosedBoxInTheVoxelLayout() {
        SpriteMesh mesh = SpriteMesher.mesh(new int[]{O}, 1, 1, SpriteMesher.Params.voxelCompatible());
        assertEquals(6, mesh.quadCount());
        assertEquals(24, mesh.vertexCount());
        assertEquals(12, mesh.triangleCount());
        for (int d = SpriteMesh.FRONT; d <= SpriteMesh.BOTTOM; d++) assertEquals(1, mesh.quadCount(d));
        // The cell of a 1 x 1 sprite is centred at (0.01, 0.29, 0) with edge 0.02 (its grid is
        // shifted half a cell from the sprite centre, toward the picture's left = +X since the front faces -Z).
        float h = SpriteMesher.PIXEL_SIZE / 2;
        float cx = SpriteMesher.PIXEL_SIZE / 2;
        float cy = -SpriteMesher.PIXEL_SIZE / 2 + SpriteMesher.LIFT;
        assertArrayEquals(new float[]{cx - h, cy - h, -h}, mesh.boundsMin(), 1e-6f);
        assertArrayEquals(new float[]{cx + h, cy + h, h}, mesh.boundsMax(), 1e-6f);
    }

    @Test
    void boundsAreTheUnionOfThePixelsCells() {
        int w = 16, hgt = 16;
        BufferedImage img = new BufferedImage(w, hgt, BufferedImage.TYPE_INT_ARGB);
        for (int y = 2; y < 14; y++) {
            for (int x = 3 + y / 4; x < 9 + y / 3; x++) img.setRGB(x, y, O);
        }
        SpriteMesh mesh = SpriteMesher.mesh(img, SpriteMesher.Params.voxelCompatible());
        float[] min = {Float.MAX_VALUE, Float.MAX_VALUE};
        float[] max = {-Float.MAX_VALUE, -Float.MAX_VALUE};
        float p = SpriteMesher.PIXEL_SIZE, s = p / 2;
        for (int y = 0; y < hgt; y++) {
            for (int x = 0; x < w; x++) {
                if (img.getRGB(x, y) != O) continue;
                float cx = w * p / 2 - x * p, cy = -hgt * p / 2 + (hgt - 1 - y) * p + SpriteMesher.LIFT;
                min[0] = Math.min(min[0], cx - s);
                min[1] = Math.min(min[1], cy - s);
                max[0] = Math.max(max[0], cx + s);
                max[1] = Math.max(max[1], cy + s);
            }
        }
        assertEquals(min[0], mesh.boundsMin()[0], 1e-6f);
        assertEquals(min[1], mesh.boundsMin()[1], 1e-6f);
        assertEquals(max[0], mesh.boundsMax()[0], 1e-6f);
        assertEquals(max[1], mesh.boundsMax()[1], 1e-6f);
        assertEquals(-s, mesh.boundsMin()[2], 1e-7f);
        assertEquals(s, mesh.boundsMax()[2], 1e-7f);
        // The image and the int[] overloads agree.
        SpriteMesh fromInts = SpriteMesher.mesh(img.getRGB(0, 0, w, hgt, null, 0, w), w, hgt,
            SpriteMesher.Params.voxelCompatible());
        assertArrayEquals(mesh.positions(), fromInts.positions());
        assertArrayEquals(mesh.uvs(), fromInts.uvs());
    }

    @Test
    void mergeAndPerPixelCoverTheSameTexels() {
        SpriteMesh merged = SpriteMesher.mesh(lSprite(), 4, 3, SpriteMesher.Params.voxelCompatible());
        SpriteMesh perPixel = SpriteMesher.mesh(lSprite(), 4, 3,
            SpriteMesher.Params.voxelCompatible().withMerge(false));
        assertEquals(5, merged.opaquePixels());
        assertEquals(10, merged.quadCount());
        assertEquals(5 * 2 + 12, perPixel.quadCount());
        assertEquals(texelArea(merged), texelArea(perPixel));
        // Face id = quad index, two triangles per quad.
        int[] faces = merged.triangleFaceIds();
        for (int t = 0; t < faces.length; t++) assertEquals(t / 2, faces[t]);
        // The first front quad is the column x 0, rows 0..3.
        assertArrayEquals(new int[]{0, 0, 1, 3}, java.util.Arrays.copyOf(merged.quadTexels(), 4));
    }

    @Test
    void malformedInputReportsTheNativeReason() {
        IllegalArgumentException e = assertThrows(IllegalArgumentException.class,
            () -> SpriteMesher.mesh(new int[]{O}, 1, 1, SpriteMesher.Params.voxelCompatible().withDepth(0f)));
        assertTrue(e.getMessage().contains("depth"), e.getMessage());
        assertThrows(IllegalArgumentException.class, () -> SpriteMesher.mesh(new int[]{O}, 2, 2,
            SpriteMesher.Params.voxelCompatible()));
    }

    @Test
    void omoRoundTripKeepsTheMeshUvsAndMappings() throws Exception {
        SpriteMesh mesh = SpriteMesher.mesh(lSprite(), 4, 3, SpriteMesher.Params.voxelCompatible());
        byte[] png = SpriteMeshOmo.png(lSprite(), 4, 3);
        byte[] omo = SpriteMeshOmo.build(mesh, png, "test_sprite");

        try (OmoDocument doc = OmoDocument.read(omo)) {
            assertEquals("test_sprite", doc.objectName());
            OMOFormat.MeshData data = doc.mesh();
            assertArrayEquals(mesh.positions(), data.vertices());
            assertArrayEquals(mesh.uvs(), data.texCoords());
            assertArrayEquals(mesh.indices(), data.indices());
            assertArrayEquals(mesh.triangleFaceIds(), data.triangleToFaceId());
            assertTrue(doc.parts().isEmpty());
            assertNull(doc.shading(), "no shading section: every face flat");
            List<OMOFormat.FaceMappingEntry> mappings = doc.faceMappings();
            assertEquals(mesh.quadCount(), mappings.size());
            for (OMOFormat.FaceMappingEntry m : mappings) {
                assertEquals(SpriteMeshOmo.MATERIAL_ID, m.materialId());
                int[] texels = java.util.Arrays.copyOfRange(mesh.quadTexels(), 4 * m.faceId(), 4 * m.faceId() + 4);
                assertArrayEquals(new float[]{texels[0] / 4f, texels[1] / 3f, texels[2] / 4f, texels[3] / 3f},
                    new float[]{m.u0(), m.v0(), m.u1(), m.v1()});
                assertFalse(m.autoResize());
            }
            assertEquals(1, doc.materials().size());
            assertArrayEquals(png, doc.materialImages().get(SpriteMeshOmo.MATERIAL_IMAGE));
        }

        OMOReader.ReadResult read = new OMOReader().read(omo);
        EntityGeometry geometry = EntityModelLoader.buildGeometry(read);
        assertEquals(mesh.vertexCount(), geometry.vertices().length / 3);
        assertEquals(mesh.triangleCount(), geometry.indices().length / 3);
        assertArrayEquals(mesh.uvs(), geometry.texCoords());
        assertNull(geometry.normals(), "flat shading: no corner normals");
        assertEquals(1, geometry.parts().size());
        assertEquals("synthetic:root", geometry.parts().get(0).id());
        List<EntityFace> faces = geometry.parts().get(0).faces();
        assertEquals(mesh.quadCount(), faces.size());
        for (EntityFace f : faces) {
            assertEquals(SpriteMeshOmo.MATERIAL_ID, f.materialId());
            assertEquals(6, f.indexCount());
        }
        MaterialImage image = geometry.materials().get(SpriteMeshOmo.MATERIAL_ID);
        assertEquals(4, image.width());
        assertEquals(3, image.height());
    }

    /** The texels each direction covers, as a set of "dir:x:y" (each exactly once). */
    private static Set<String> texelArea(SpriteMesh mesh) {
        Set<String> out = new HashSet<>();
        int[] dirs = mesh.quadDirections();
        int[] tx = mesh.quadTexels();
        for (int q = 0; q < dirs.length; q++) {
            for (int y = tx[4 * q + 1]; y < tx[4 * q + 3]; y++) {
                for (int x = tx[4 * q]; x < tx[4 * q + 2]; x++) {
                    assertTrue(out.add(dirs[q] + ":" + x + ":" + y), "texel covered twice");
                }
            }
        }
        return out;
    }
}
