package com.openmason.engine.entity.model;

import com.openmason.engine.format.omo.OMOFormat;
import com.openmason.engine.format.omo.OMOReader;
import com.openmason.engine.format.omo.OmoDocument;
import com.openmason.engine.rig.Rig;
import com.openmason.engine.rig.RigMorphs;
import com.openmason.engine.rig.Skin;
import org.junit.jupiter.api.Tag;
import org.junit.jupiter.api.Test;

import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.Collections;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.stream.Stream;
import java.util.zip.ZipEntry;
import java.util.zip.ZipFile;

import static org.junit.jupiter.api.Assertions.assertArrayEquals;
import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertNotNull;
import static org.junit.jupiter.api.Assertions.assertTrue;

/**
 * The native loader (OpenMason #196) makes of a model what the Java one made of it ({@link FrozenEntityModelLoader}): the same
 * numbers in the same order. {@code -Dopenmason.model.parity.assets=<resources folder>} takes a game's current assets instead
 * of the fixtures.
 */
class EntityModelLoaderParityTest {

    private static final Path FIXTURES = Path.of("../../test-fixtures/stonebreak/resources").toAbsolutePath().normalize();

    /** Two parts that share an edge, on a bone, with everything OMO 1.9 has. */
    private static byte[] everything() throws IOException {
        try (OmoDocument doc = OmoDocument.create()) {
            doc.setObjectName("everything");
            float[] v = {0, 0, 0, 1, 0, 0, 1, 1, 0.5f, 0, 1, 0, 2, 0, 0, 2, 1, 0, 9, 9, 9};
            float[] uv = {0, 0, 1, 0, 1, 1, 0, 1, 0.5f, 0, 0.5f, 1, 0, 0};
            // The second part takes vertices 1 and 2 of the first; vertex 6 belongs to nobody.
            doc.setMesh(new OMOFormat.MeshData(v, uv, new int[]{0, 1, 2, 0, 2, 3, 1, 4, 5, 1, 5, 2, 0, 1, 3}, new int[]{0, 0, 1, 1, 7}, null));
            doc.setParts(List.of(
                    new OMOFormat.PartEntry("a", "left", 0, 1, 0, 1, 2, 3, 10, 0, 0, 1, 1, 1, 0, 4, 0, 6, 0, 1, true, false, "b0", null),
                    new OMOFormat.PartEntry("b", "right", 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 2, 1, 1, 5, 6, 6, 1, 1, false, false, "a", null),
                    new OMOFormat.PartEntry("c", "empty", 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 0, 0, 0, 0, 2, 0, true, false, "nobody", null)));
            doc.setBones(List.of(new OMOFormat.BoneEntry("b0", "root", null, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 1, 0),
                    new OMOFormat.BoneEntry("b1", "tip", "b0", 0, 1, 0, 0, 0, 0, 0, 45, 0, 0, 1, 0)));
            doc.setSkin(new OMOFormat.SkinData(List.of("b1", "gone", "b0"), List.of(new OMOFormat.PartSkin("a", List.of(
                    new OMOFormat.SkinVertex(1, new int[]{0, 2}, new float[]{0.25f, 0.75f}),
                    new OMOFormat.SkinVertex(2, new int[]{1, 0}, new float[]{0.5f, 0.5f}),
                    new OMOFormat.SkinVertex(3, new int[]{1}, new float[]{1f}))))));
            doc.setMaterials(List.of(
                    new OMOFormat.MaterialEntry(3, "red", null, "OPAQUE", false, -1, new float[]{1, 0, 0, 1}),
                    new OMOFormat.MaterialEntry(4, "nothing", null, "OPAQUE", false, -1),
                    new OMOFormat.MaterialEntry(5, "unused", null, "OPAQUE", false, -1, new float[]{0, 1, 0, 1})));
            doc.setFaceMappings(List.of(new OMOFormat.FaceMappingEntry(0, 3, 0, 0, 1, 1, 0, false),
                    new OMOFormat.FaceMappingEntry(1, 4, 0, 0, 1, 1, 0, false)));
            doc.setShading(new OMOFormat.ShadingData(new int[]{0b10}, null, 60f, new int[]{0}, new short[]{100, -200}));
            doc.setVertexGroups(List.of(
                    new OMOFormat.VertexGroupData("covered", List.of(new OMOFormat.GroupPart("a", new int[]{0, 1, 2}, new float[]{1, 1, 0.5f}))),
                    new OMOFormat.VertexGroupData("rest", List.of(new OMOFormat.GroupPart("b", new int[]{0, 3, 4, 99}, new float[]{1, 1, 1, 1})))));
            doc.setMorphs(List.of(new OMOFormat.MorphData("wide", 0.5f, -1, 2, List.of(
                    new OMOFormat.MorphPart("a", new int[]{1, 3}, new float[]{1, 0, 0, 0, 2, 0}, null)))));
            doc.setAttachmentPoints(List.of(new OMOFormat.AttachmentPointEntry("s", "hand", "a", "left", 1, 2, 3, 4, 5, 6, 1, 1, 2)));
            return doc.write();
        }
    }

    @Test
    void aModelWithEverythingLoadsAsItDid() throws IOException {
        byte[] omo = everything();
        EntityGeometry g = compare("everything", omo);
        assertEquals(9, g.vertices().length / 3, "two vertices were shared");
        assertNotNull(g.normals());
        assertNotNull(g.maskPlan());
        assertNotNull(g.morphs());
        assertEquals(2, g.rig().influences().size());
    }

    @Test
    void aModelWithoutPartsLoadsAsItDid() throws IOException {
        try (OmoDocument doc = OmoDocument.create()) {
            doc.setObjectName("bare");
            doc.setMesh(new OMOFormat.MeshData(new float[]{0, -2, 0, 1, 0, 0, 0, 1, 0}, null, new int[]{0, 1, 2}, new int[]{4}, null));
            EntityGeometry g = compare("bare", doc.write());
            assertEquals("bare", g.parts().getFirst().name());
            assertEquals(-2f, g.restMinY());
            assertEquals(0, g.texCoords().length);
        }
    }

    /** Every model of every container, its variants and states. */
    @Test
    @Tag("data")
    void everyAssetLoadsAsItDid() throws Exception {
        String assets = System.getProperty("openmason.model.parity.assets", "");
        Map<String, byte[]> models = models(assets.isBlank() ? FIXTURES : Path.of(assets));
        assertTrue(models.size() > 50, "only " + models.size() + " models");
        List<String> different = Collections.synchronizedList(new ArrayList<>());
        models.entrySet().parallelStream().forEach(m -> {
            try {
                compare(m.getKey(), m.getValue());
            } catch (Throwable t) {
                different.add(m.getKey() + ": " + t.getMessage());
            }
        });
        assertEquals(List.of(), different, "of " + models.size());
    }

    private static Map<String, byte[]> models(Path root) throws IOException {
        Map<String, byte[]> out = new LinkedHashMap<>();
        List<Path> files;
        try (Stream<Path> walk = Files.walk(root)) {
            files = walk.filter(f -> f.toString().matches(".*\\.(sbe|sbo|omo)")).sorted().toList();
        }
        for (Path file : files) {
            String name = root.relativize(file).toString();
            if (name.endsWith(".omo")) {
                out.put(name, Files.readAllBytes(file));
                continue;
            }
            try (ZipFile zip = new ZipFile(file.toFile())) {
                for (ZipEntry e : Collections.list(zip.entries())) {
                    if (e.getName().endsWith(".omo")) out.put(name + "!" + e.getName(), zip.getInputStream(e).readAllBytes());
                }
            }
        }
        return out;
    }

    /** From the bytes, and from what the reader made of them. */
    private static EntityGeometry compare(String name, byte[] omo) throws IOException {
        OMOReader.ReadResult read = new OMOReader().read(omo);
        EntityGeometry was = FrozenEntityModelLoader.buildGeometry(read);
        EntityGeometry is = EntityModelLoader.build(EntityModelSource.modelOnly(name, omo)).geometryFor(EntityAsset.DEFAULT_VARIANT);
        same(was, is);
        same(was, EntityModelLoader.buildGeometry(read));
        return is;
    }

    private static void same(EntityGeometry was, EntityGeometry is) {
        assertArrayEquals(was.vertices(), is.vertices(), "positions");
        assertArrayEquals(was.texCoords(), is.texCoords(), "UVs");
        assertArrayEquals(was.indices(), is.indices(), "indices");
        assertArrayEquals(was.normals(), is.normals(), "normals");
        assertEquals(was.parts(), is.parts(), "parts and faces");
        assertEquals(was.attachmentPoints(), is.attachmentPoints(), "sockets");
        assertEquals(was.restMinY(), is.restMinY(), "lowest point");

        assertEquals(was.materials().keySet(), is.materials().keySet(), "materials");
        was.materials().forEach((id, image) -> {
            MaterialImage now = is.materials().get(id);
            assertEquals(image.width() + " x " + image.height(), now.width() + " x " + now.height(), "picture " + id);
            assertArrayEquals(image.rgba(), now.rgba(), "picture " + id);
            assertArrayEquals(image.baseColor(), now.baseColor(), "colour " + id);
        });

        assertEquals(was.rig().joints(), is.rig().joints(), "joints");
        assertEquals(was.rig().partCount(), is.rig().partCount(), "parts of the rig");
        assertArrayEquals(was.rig().partJointOfVertex(), is.rig().partJointOfVertex(), "the part of a vertex");
        assertEquals(was.rig().influences().size(), is.rig().influences().size(), "weighted vertices");
        for (int i = 0; i < was.rig().influences().size(); i++) {
            Skin.Influence a = was.rig().influences().get(i);
            Skin.Influence b = is.rig().influences().get(i);
            assertEquals(a.vertex(), b.vertex(), "weighted vertex");
            assertArrayEquals(a.joints(), b.joints(), "joints of vertex " + a.vertex());
            assertArrayEquals(a.weights(), b.weights(), "weights of vertex " + a.vertex());
        }
        assertArrayEquals(was.rig().packed().ranges(), is.rig().packed().ranges(), "packed skin");
        assertArrayEquals(was.rig().packed().influences(), is.rig().packed().influences(), "packed skin");
        Rig a = was.rig().rig();
        Rig b = is.rig().rig();
        assertEquals(a.flags(), b.flags(), "flags of the rig");
        assertEquals(a.headJoint(), b.headJoint(), "head");
        assertEquals(a.morphCount(), b.morphCount(), "shape keys of the rig");

        RigMorphs m = was.morphs();
        assertEquals(m == null, is.morphs() == null, "shape keys");
        if (m != null) {
            assertEquals(m.targets(), is.morphs().targets(), "shape keys");
            assertArrayEquals(m.pack().ranges(), is.morphs().pack().ranges(), "shape keys");
            assertArrayEquals(m.pack().deltas(), is.morphs().pack().deltas(), "shape keys");
            assertArrayEquals(m.pack().normals(), is.morphs().pack().normals(), "shape keys");
        }
        assertEquals(was.maskPlan() == null, is.maskPlan() == null, "vertex groups");
        if (was.maskPlan() != null) {
            assertEquals(was.maskPlan().info(), is.maskPlan().info(), "mask plan");
            assertEquals(was.maskPlan().groupNames(), is.maskPlan().groupNames(), "vertex groups");
            assertArrayEquals(was.maskPlan().permutation(), is.maskPlan().permutation(), "mask plan");
            for (String group : was.maskPlan().groupNames()) {
                assertArrayEquals(was.maskPlan().ranges(List.of(group), null), is.maskPlan().ranges(List.of(group), null), "without " + group);
                assertArrayEquals(was.maskPlan().ranges(null, List.of(group)), is.maskPlan().ranges(null, List.of(group)), "only " + group);
            }
        }
    }
}
