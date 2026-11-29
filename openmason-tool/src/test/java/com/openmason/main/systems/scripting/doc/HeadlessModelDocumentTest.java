package com.openmason.main.systems.scripting.doc;

import com.openmason.engine.format.omo.OMOFormat;
import com.openmason.engine.modeling.parts.ModelPartDescriptor;
import com.openmason.engine.modeling.parts.PartShapeFactory;
import org.joml.Vector3f;
import org.junit.jupiter.api.Test;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertNotNull;
import static org.junit.jupiter.api.Assertions.assertNull;
import static org.junit.jupiter.api.Assertions.assertTrue;

/**
 * Wiring smoke test: the GL-free document rebuilds its combined mesh through
 * the part manager and exposes it as OMO MeshData — no GL context anywhere.
 */
class HeadlessModelDocumentTest {

    @Test
    void emptyDocumentHasNoMeshData() {
        assertNull(new HeadlessModelDocument().extractMeshData());
    }

    @Test
    void addingACubeProducesCombinedMeshData() {
        HeadlessModelDocument doc = new HeadlessModelDocument();
        ModelPartDescriptor part = doc.parts().addPartFromGeometry(
                "body",
                PartShapeFactory.createGeometry(PartShapeFactory.Shape.CUBE, "body", new Vector3f(2, 2, 2)),
                new Vector3f());

        assertNotNull(part.meshRange(), "part should get a mesh range from the rebuild");
        OMOFormat.MeshData mesh = doc.extractMeshData();
        assertNotNull(mesh);
        assertTrue(mesh.vertices().length > 0);
        assertEquals(mesh.indices().length / 3, mesh.triangleToFaceId().length);
        assertEquals("FLAT", mesh.uvMode());
    }

    @Test
    void inconsistentGeometryIsRejectedBeforeRegistration() {
        // Indices referencing vertices past the array must be refused up front —
        // once registered, such a part poisons every later combined rebuild
        // (out-of-bounds deep in MeshImporter, long after the bad data entered).
        HeadlessModelDocument doc = new HeadlessModelDocument();
        var badGeo = com.openmason.engine.modeling.parts.PartMeshRebuilder.PartGeometry.of(
                new float[]{0, 0, 0, 1, 0, 0, 0, 1, 0}, // 3 vertices
                new float[6],
                new int[]{0, 1, 3},                       // index 3 out of range
                new int[]{0});
        org.junit.jupiter.api.Assertions.assertThrows(IllegalArgumentException.class,
                () -> doc.parts().addPartFromGeometry("bad", badGeo, new Vector3f()));
        assertEquals(0, doc.parts().getPartCount(), "nothing may be registered on rejection");
        assertNull(doc.extractMeshData());
    }

    @Test
    void removingTheOnlyPartClearsMeshData() {
        HeadlessModelDocument doc = new HeadlessModelDocument();
        ModelPartDescriptor part = doc.parts().addPartFromGeometry(
                "body",
                PartShapeFactory.createGeometry(PartShapeFactory.Shape.CUBE, "body", new Vector3f(1, 1, 1)),
                new Vector3f());
        doc.parts().removePart(part.id());
        assertNull(doc.extractMeshData());
    }

    private static ModelPartDescriptor cube(HeadlessModelDocument doc, String name) {
        return doc.parts().addPartFromGeometry(name,
                PartShapeFactory.createGeometry(PartShapeFactory.Shape.CUBE, name, new Vector3f(1, 1, 1)),
                new Vector3f());
    }

    /** Gives every face of {@code part} material {@code material}. */
    private static void paint(HeadlessModelDocument doc, ModelPartDescriptor part, int material) {
        var range = doc.parts().getPartById(part.id()).orElseThrow().meshRange();
        for (int f = range.faceStart(); f < range.faceStart() + range.faceCount(); f++) {
            doc.faceTextures().setFaceMapping(new com.openmason.engine.modeling.uv.FaceTextureMapping(f, material,
                    com.openmason.engine.modeling.uv.FaceTextureMapping.FULL_REGION,
                    com.openmason.engine.modeling.uv.FaceTextureMapping.UVRotation.NONE, false));
        }
    }

    private static java.util.Map<Integer, Integer> materialsByFace(HeadlessModelDocument doc) {
        java.util.Map<Integer, Integer> out = new java.util.TreeMap<>();
        for (var m : doc.faceTextures().getAllMappings()) out.put(m.faceId(), m.materialId());
        return out;
    }

    @Test
    void removingAPartDropsItsFaceMappingsAndKeepsTheOthersOnTheirFaces() {
        // Deleting parts used to leave the deleted faces' texture mappings behind under their old ids; a save wrote
        // them (18,317 mappings for a 699-face garment) and the file then failed to load (user 2026-11-29).
        HeadlessModelDocument doc = new HeadlessModelDocument();
        ModelPartDescriptor a = cube(doc, "a");
        ModelPartDescriptor b = cube(doc, "b");
        ModelPartDescriptor c = cube(doc, "c");
        paint(doc, a, 11);
        paint(doc, b, 12);
        paint(doc, c, 13);
        int perCube = doc.parts().getPartById(a.id()).orElseThrow().meshRange().faceCount();

        // The split_outfit case: keep one part, remove the ones after it - no face moves onto their old ids.
        doc.parts().removePart(b.id());
        doc.parts().removePart(c.id());
        assertEquals(0, doc.parts().getPartById(a.id()).orElseThrow().meshRange().faceStart());
        java.util.Map<Integer, Integer> expected = new java.util.TreeMap<>();
        for (int f = 0; f < perCube; f++) expected.put(f, 11);
        assertEquals(expected, materialsByFace(doc), "the removed parts' mappings are gone");

        // and removing a part in front of another moves the other's mappings with its faces
        ModelPartDescriptor d = cube(doc, "d");
        paint(doc, d, 14);
        doc.parts().removePart(a.id());
        expected.clear();
        for (int f = 0; f < perCube; f++) expected.put(f, 14);
        assertEquals(expected, materialsByFace(doc), "only the remaining faces keep mappings, with their own material");
    }

    @Test
    void aHiddenPartKeepsItsMappingsWhenAnEarlierPartIsRemoved() {
        HeadlessModelDocument doc = new HeadlessModelDocument();
        ModelPartDescriptor a = cube(doc, "a");
        ModelPartDescriptor b = cube(doc, "b");
        paint(doc, a, 21);
        paint(doc, b, 22);
        doc.parts().setPartVisible(b.id(), false);
        int perCube = doc.parts().getPartById(a.id()).orElseThrow().meshRange().faceCount();

        doc.parts().removePart(a.id());

        assertEquals(0, doc.parts().getPartById(b.id()).orElseThrow().meshRange().faceStart());
        java.util.Map<Integer, Integer> expected = new java.util.TreeMap<>();
        for (int f = 0; f < perCube; f++) expected.put(f, 22);
        assertEquals(expected, materialsByFace(doc), "the hidden part's mappings moved with its faces");
        doc.parts().setPartVisible(b.id(), true);
        assertEquals(expected, materialsByFace(doc), "and are still on them when it is shown");
    }
}
