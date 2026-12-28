package com.openmason.main.systems.rendering.model.io.omo;

import com.openmason.engine.format.omo.CendaShadingStore;
import com.openmason.engine.format.omo.OMOFormat;
import com.openmason.engine.modeling.EditableModel;
import com.openmason.engine.modeling.core.NativeModel;
import com.openmason.engine.modeling.parts.MeshRange;
import com.openmason.engine.modeling.parts.ModelPartDescriptor;
import com.openmason.engine.modeling.parts.ModelPartManager;
import com.openmason.engine.modeling.parts.PartMeshRebuilder;
import com.openmason.engine.modeling.parts.PartShapeFactory;
import com.openmason.engine.modeling.parts.PartTransform;
import com.openmason.engine.modeling.uv.FaceTextureMapping;
import com.openmason.engine.modeling.uv.MaterialDefinition;
import com.openmason.engine.rig.CendaRig;
import com.openmason.engine.rig.Skin;
import com.openmason.main.systems.rendering.model.editable.BlockModel;
import com.openmason.main.systems.rendering.model.editable.CubeGeometry;
import com.openmason.main.systems.skeleton.BoneStore;
import com.openmason.main.systems.skeleton.RigWiring;
import com.openmason.main.systems.skeleton.SkinStore;
import com.openmason.main.systems.skeleton.vertexdata.VertexDataAuthoring;
import org.joml.Vector3f;
import org.junit.jupiter.api.BeforeAll;
import org.junit.jupiter.api.DynamicTest;
import org.junit.jupiter.api.Tag;
import org.junit.jupiter.api.Test;
import org.junit.jupiter.api.TestFactory;
import org.junit.jupiter.api.io.TempDir;

import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.TreeMap;
import java.util.TreeSet;
import java.util.stream.Stream;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertNotNull;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/** Topology edits and the data they do not touch, through the editor's headless OMO save/open path. */
@Tag("regression")
class OmoTopologyEditRoundTripTest {

    private static final float EPSILON = 1e-5f;

    @TempDir
    Path dir;

    @BeforeAll
    static void needsNative() {
        assumeTrue(NativeModel.isAvailable(), "native model editing unavailable");
        assumeTrue(CendaRig.isAvailable(), () -> "native rig unavailable: " + CendaRig.unavailableReason());
        assumeTrue(CendaShadingStore.isAvailable(),
                () -> "native shading unavailable: " + CendaShadingStore.unavailableReason());
    }

    private enum Operation {
        EXTRUDE, INSET, DELETE, DELETE_CREATE, SUBDIVIDE, INSERT_EDGE, MERGE, SCALE
    }

    private enum Setup {
        ONE("first", "first"),
        TRANSFORMED("first", "first"),
        TWO_FIRST("first", "second"),
        TWO_SECOND("second", "first"),
        CHILD("child", "parent");

        private final String editPart;
        private final String otherPart;

        Setup(String editPart, String otherPart) {
            this.editPart = editPart;
            this.otherPart = otherPart;
        }
    }

    @TestFactory
    Stream<DynamicTest> topologyEditsSurviveSaveOpen() {
        return Arrays.stream(Operation.values()).flatMap(operation -> Arrays.stream(Setup.values())
                .map(setup -> DynamicTest.dynamicTest(operation + " on " + setup, () -> survivesSaveOpen(operation, setup))));
    }

    private record Weighted(String part, float[] position, List<String> joints, float[] weights) {}

    private record MorphExpectation(String part, float[] position, float[] delta) {}

    private void survivesSaveOpen(Operation operation, Setup setup) throws Exception {
        HeadlessOmo.Session before = newSession(setup);
        apply(operation, before.model(), setup.editPart);

        Map<Integer, List<float[]>> expected = faces(before.model());
        assertTrue(!expected.isEmpty(), "the edit produced no faces");
        int triangles = before.model().getTriangleCount();
        Path file = dir.resolve("roundtrip.omo");
        HeadlessOmo.save(before, file);

        HeadlessOmo.Session after = HeadlessOmo.open(file);
        assertSameFaces(expected, faces(after.model()), operation + " on " + setup + " after open");
        assertEquals(triangles, after.model().getTriangleCount(), operation + " on " + setup + " triangles");

        ModelPartManager parts = after.model().getPartManager();
        PartTransform transform = part(parts, setup.otherPart).transform();
        parts.setPartTransform(setup.otherPart, transform.withTranslation(new Vector3f(4, -3, 2)));
        parts.setPartTransform(setup.otherPart, transform);
        assertSameFaces(expected, faces(after.model()), operation + " on " + setup + " after moving back");
        assertEquals(triangles, after.model().getTriangleCount(),
                operation + " on " + setup + " triangles after moving back");
    }

    @Test
    void extrudingTheFirstCubeKeepsPartFaceRanges() throws Exception {
        HeadlessOmo.Session before = newSession(Setup.TWO_FIRST);
        int face = part(before.model().getPartManager(), "first").meshRange().faceStart() + 2;
        assertNotNull(before.model().extrudeFaces(new int[]{face}, 0.5f));

        Path file = dir.resolve("parts.omo");
        HeadlessOmo.save(before, file);
        HeadlessOmo.Session after = HeadlessOmo.open(file);

        assertEquals(16, after.model().getFaceCount());
        assertEquals(10, part(after.model().getPartManager(), "first").meshRange().faceCount());
        assertEquals(6, part(after.model().getPartManager(), "second").meshRange().faceCount());
    }

    @Test
    void uneditedDataSurvivesExtrudeAndRoundTrip() throws Exception {
        HeadlessOmo.Session before = newSession(Setup.TWO_FIRST);
        ModelPartManager parts = before.model().getPartManager();
        int materialId = 77;
        FaceTextureMapping.UVRegion rectangle =
                new FaceTextureMapping.UVRegion(0.1f, 0.2f, 0.7f, 0.8f);
        before.model().getFaceTextureManager().registerMaterial(new MaterialDefinition(materialId, "Patch", 0,
                MaterialDefinition.RenderLayer.OPAQUE, MaterialDefinition.MaterialProperties.NONE));
        before.model().getFaceTextureManager().setFaceMapping(new FaceTextureMapping(7, materialId, rectangle,
                FaceTextureMapping.UVRotation.NONE, false));
        before.model().getShading().setSmooth(new int[]{8, 9}, true);

        before.bones().setBones(List.of(new OMOFormat.BoneEntry("bone", "Bone", null,
                0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0)));
        int joint = before.skins().jointIndex("bone");
        int[] firstVertices = verticesNotOnFace(parts, "first", 2, 2);
        int[] secondVertices = verticesNotOnFace(parts, "second", -1, 2);
        weigh(before, "first", firstVertices, joint);
        weigh(before, "second", secondVertices, joint);
        List<Weighted> expectedWeights = List.of(
                weightedAt(before, "first", firstVertices[0], "bone"),
                weightedAt(before, "first", firstVertices[1], "bone"),
                weightedAt(before, "second", secondVertices[0], "bone"),
                weightedAt(before, "second", secondVertices[1], "bone"));

        int morphVertex = firstVertices[0];
        float[] morphDelta = {0.25f, -0.5f, 0.75f};
        MorphExpectation expectedMorph = new MorphExpectation("first",
                localPosition(parts, "first", morphVertex), morphDelta);
        before.data().shapeKeys().add("Lift", 0f, 0f, 1f, List.of(
                new OMOFormat.MorphPart("first", new int[]{morphVertex}, morphDelta, null)), false);
        before.model().refreshUVs();

        int editFace = part(parts, "first").meshRange().faceStart() + 2;
        assertNotNull(before.model().extrudeFaces(new int[]{editFace}, 0.5f));
        assertUneditedData(before, expectedWeights, expectedMorph, materialId, rectangle);

        Path file = dir.resolve("data.omo");
        HeadlessOmo.save(before, file);
        HeadlessOmo.Session after = HeadlessOmo.open(file);
        assertUneditedData(after, expectedWeights, expectedMorph, materialId, rectangle);
    }

    private HeadlessOmo.Session newSession(Setup setup) throws IOException {
        EditableModel model = new EditableModel();
        ModelPartManager parts = model.getPartManager();
        switch (setup) {
            case ONE -> addCube(parts, "first");
            case TRANSFORMED -> {
                ModelPartDescriptor only = addCube(parts, "first");
                parts.setPartTransform(only.id(), transform(new Vector3f(2, 1, -1), new Vector3f(10, 25, -15)));
            }
            case TWO_FIRST, TWO_SECOND -> {
                addCube(parts, "first");
                ModelPartDescriptor second = addCube(parts, "second");
                parts.setPartTransform(second.id(), transform(new Vector3f(2, 0, 0), new Vector3f()));
            }
            case CHILD -> {
                ModelPartDescriptor parent = addCube(parts, "parent");
                ModelPartDescriptor child = addCube(parts, "child");
                parts.setPartTransform(parent.id(),
                        transform(new Vector3f(1, 2, -1), new Vector3f(15, 30, -20)));
                parts.setPartTransform(child.id(),
                        transform(new Vector3f(0.5f, 0.25f, 0.75f), new Vector3f(5, -10, 15)));
                assertTrue(parts.setPartParent(child.id(), parent.id()));
            }
        }

        Path texture = dir.resolve("texture.omt");
        Files.write(texture, new byte[]{1, 2, 3, 4});
        BlockModel block = new BlockModel("RoundTrip", new CubeGeometry(), texture);
        BoneStore bones = new BoneStore();
        SkinStore skins = new SkinStore();
        RigWiring.connect(parts, bones, skins);
        VertexDataAuthoring data = new VertexDataAuthoring(parts);
        return new HeadlessOmo.Session(model, block, bones, skins, data);
    }

    private static ModelPartDescriptor addCube(ModelPartManager parts, String id) {
        return parts.addPartFromGeometry(id, id,
                PartShapeFactory.createGeometry(PartShapeFactory.Shape.CUBE, id, new Vector3f(1, 1, 1)),
                new Vector3f());
    }

    private static PartTransform transform(Vector3f position, Vector3f rotation) {
        return new PartTransform(new Vector3f(), position, rotation, new Vector3f(1, 1, 1));
    }

    private static void apply(Operation operation, EditableModel model, String partId) {
        ModelPartDescriptor part = part(model.getPartManager(), partId);
        int face = part.meshRange().faceStart() + 2;
        int[] loop = model.getTopology().getFace(face).vertexIndices().clone();
        assertEquals(4, loop.length, "the selected cube face is a quad");
        switch (operation) {
            case EXTRUDE -> assertNotNull(model.extrudeFaces(new int[]{face}, 0.35f));
            case INSET -> assertNotNull(model.insetFaces(new int[]{face}, 0.1f));
            case DELETE -> assertTrue(model.deleteFace(face));
            case DELETE_CREATE -> {
                assertTrue(model.deleteFace(face));
                assertTrue(model.createFaceFromVertices(loop));
            }
            case SUBDIVIDE -> assertTrue(model.subdivideEdgeAtParameter(loop[0], loop[1], 0.25f) >= 0);
            case INSERT_EDGE -> assertTrue(model.insertEdgeBetweenVertices(loop[0], loop[2]));
            case MERGE -> assertTrue(model.mergeVertices(loop[0], new int[]{loop[1]}));
            case SCALE -> assertTrue(model.scaleFaces(
                    new int[]{face, part.meshRange().faceStart()}, 1.5f, null));
        }
    }

    /** Face id -> ordered corner positions, using the editable face loops rather than triangle corners. */
    private static Map<Integer, List<float[]>> faces(EditableModel model) {
        Map<Integer, List<float[]>> out = new TreeMap<>();
        var topology = model.getTopology();
        if (topology == null) return out;
        float[] positions = model.getAllUniqueVertexPositions();
        assertNotNull(positions);
        for (int faceId = 0; faceId < topology.getFaceCount(); faceId++) {
            var face = topology.getFace(faceId);
            if (face == null) continue;
            List<float[]> loop = new ArrayList<>();
            for (int vertex : face.vertexIndices()) {
                assertTrue(vertex >= 0 && vertex < positions.length / 3, "valid vertex in face " + faceId);
                loop.add(new float[]{positions[vertex * 3], positions[vertex * 3 + 1], positions[vertex * 3 + 2]});
            }
            out.put(faceId, loop);
        }
        return out;
    }

    private static void assertSameFaces(Map<Integer, List<float[]>> expected,
                                        Map<Integer, List<float[]>> actual, String message) {
        assertEquals(expected.keySet(), actual.keySet(), message + ": face ids");
        for (int face : expected.keySet()) {
            List<float[]> a = expected.get(face);
            List<float[]> b = actual.get(face);
            assertEquals(a.size(), b.size(), message + ": corner count of face " + face);
            boolean matched = false;
            for (int start = 0; start < b.size() && !matched; start++) {
                matched = true;
                for (int i = 0; i < a.size(); i++) {
                    if (!closePosition(a.get(i), b.get((start + i) % b.size()))) {
                        matched = false;
                        break;
                    }
                }
            }
            assertTrue(matched, message + ": loop of face " + face);
        }
    }

    private static boolean closePosition(float[] a, float[] b) {
        return Math.abs(a[0] - b[0]) <= EPSILON
                && Math.abs(a[1] - b[1]) <= EPSILON
                && Math.abs(a[2] - b[2]) <= EPSILON;
    }

    private static ModelPartDescriptor part(ModelPartManager parts, String id) {
        return parts.getPartById(id).orElseThrow();
    }

    private static int[] verticesNotOnFace(ModelPartManager parts, String partId, int localFace, int count) {
        PartMeshRebuilder.PartGeometry geometry = parts.getPartGeometry(partId);
        assertNotNull(geometry);
        Set<Integer> onFace = new HashSet<>();
        List<float[]> forbiddenPositions = new ArrayList<>();
        if (localFace >= 0) {
            for (int triangle = 0; triangle < geometry.triangleToFaceId().length; triangle++) {
                if (geometry.triangleToFaceId()[triangle] != localFace) continue;
                for (int corner = 0; corner < 3; corner++) {
                    int vertex = geometry.indices()[triangle * 3 + corner];
                    onFace.add(vertex);
                    forbiddenPositions.add(position(geometry.vertices(), vertex));
                }
            }
        }
        List<Integer> chosen = new ArrayList<>();
        for (int vertex = 0; vertex < geometry.vertexCount(); vertex++) {
            float[] position = position(geometry.vertices(), vertex);
            if (onFace.contains(vertex) || containsPosition(forbiddenPositions, position)) continue;
            boolean duplicate = chosen.stream().anyMatch(previous ->
                    closePosition(position(geometry.vertices(), previous), position));
            if (duplicate) continue;
            chosen.add(vertex);
            if (chosen.size() == count) break;
        }
        assertEquals(count, chosen.size(), "enough vertices outside the edited face");
        return chosen.stream().mapToInt(Integer::intValue).toArray();
    }

    private static boolean containsPosition(List<float[]> positions, float[] wanted) {
        for (float[] position : positions) if (closePosition(position, wanted)) return true;
        return false;
    }

    private static float[] position(float[] vertices, int vertex) {
        return new float[]{vertices[vertex * 3], vertices[vertex * 3 + 1], vertices[vertex * 3 + 2]};
    }

    private static float[] localPosition(ModelPartManager parts, String partId, int vertex) {
        return position(parts.getPartGeometry(partId).vertices(), vertex);
    }

    private static void weigh(HeadlessOmo.Session session, String partId, int[] vertices, int joint) {
        PartMeshRebuilder.PartGeometry geometry = session.model().getPartManager().getPartGeometry(partId);
        Skin skin = session.skins().ensureSkin(partId, geometry.vertices(), null);
        for (int vertex : vertices) skin.set(vertex, new int[]{joint}, new float[]{1f});
    }

    private static Weighted weightedAt(HeadlessOmo.Session session, String partId, int vertex, String joint) {
        return new Weighted(partId, localPosition(session.model().getPartManager(), partId, vertex),
                List.of(joint), new float[]{1f});
    }

    private static void assertUneditedData(HeadlessOmo.Session session, List<Weighted> expectedWeights,
                                           MorphExpectation expectedMorph, int materialId,
                                           FaceTextureMapping.UVRegion rectangle) {
        ModelPartManager parts = session.model().getPartManager();
        MeshRange second = part(parts, "second").meshRange();
        int mappedFace = second.faceStart() + 1;
        assertEquals(11, mappedFace, "the old face 7 after extruding the first part's face 2");
        assertMapping(session.model(), mappedFace, materialId, rectangle);
        assertEquals(Set.of(second.faceStart() + 2, second.faceStart() + 3), smoothFaces(session.model()),
                "the two original smooth faces");
        assertWeights(session, expectedWeights);
        assertMorph(session, expectedMorph);
    }

    private static void assertMapping(EditableModel model, int face, int materialId,
                                      FaceTextureMapping.UVRegion rectangle) {
        FaceTextureMapping mapping = model.getFaceTextureManager().getFaceMapping(face);
        assertNotNull(mapping, "mapping on face " + face);
        assertEquals(materialId, mapping.materialId(), "material on face " + face);
        assertEquals(rectangle, mapping.uvRegion(), "texture rectangle on face " + face);
        assertEquals(FaceTextureMapping.UVRotation.NONE, mapping.uvRotation());
        assertNotNull(model.getFaceTextureManager().getMaterial(materialId));
        assertEquals("Patch", model.getFaceTextureManager().getMaterial(materialId).name());
    }

    private static Set<Integer> smoothFaces(EditableModel model) {
        var shading = model.getShading();
        shading.summary(); // synchronize the stores with the current mesh
        Set<Integer> out = new TreeSet<>();
        int[] triangleFaces = model.getTriangleToFaceMapping();
        if (triangleFaces == null) return out;
        for (int face : Arrays.stream(triangleFaces).distinct().toArray()) {
            String key = shading.keyOfFace(face);
            CendaShadingStore store = shading.existingStore(key);
            if (store == null) continue;
            int localFace = face;
            if (!key.isEmpty()) {
                localFace -= part(model.getPartManager(), key).meshRange().faceStart();
            }
            if (store.isSmooth(localFace)) out.add(face);
        }
        return out;
    }

    private static List<Weighted> weights(HeadlessOmo.Session session) {
        List<Weighted> out = new ArrayList<>();
        List<String> jointIds = session.skins().jointIds();
        for (ModelPartDescriptor part : session.model().getPartManager().getAllParts()) {
            PartMeshRebuilder.PartGeometry geometry = session.model().getPartManager().getPartGeometry(part.id());
            Skin skin = session.skins().skinOf(part.id());
            if (geometry == null || skin == null) continue;
            for (Skin.Influence influence : skin.exportInfluences()) {
                List<String> joints = new ArrayList<>();
                for (int joint : influence.joints()) joints.add(jointIds.get(joint));
                out.add(new Weighted(part.id(), position(geometry.vertices(), influence.vertex()),
                        List.copyOf(joints), influence.weights()));
            }
        }
        return out;
    }

    private static void assertWeights(HeadlessOmo.Session session, List<Weighted> expected) {
        List<Weighted> actual = weights(session);
        for (Weighted row : actual) {
            assertTrue(expected.stream().anyMatch(wanted -> matches(row, wanted)),
                    "unexpected weights " + describe(row));
        }
        for (Weighted row : expected) {
            assertTrue(actual.stream().anyMatch(got -> matches(row, got)),
                    "missing weights " + describe(row));
        }
    }

    private static boolean matches(Weighted a, Weighted b) {
        return a.part().equals(b.part()) && closePosition(a.position(), b.position())
                && a.joints().equals(b.joints()) && close(a.weights(), b.weights());
    }

    private static boolean close(float[] a, float[] b) {
        if (a.length != b.length) return false;
        for (int i = 0; i < a.length; i++) if (Math.abs(a[i] - b[i]) > EPSILON) return false;
        return true;
    }

    private static String describe(Weighted row) {
        return row.part() + " at " + Arrays.toString(row.position()) + ": " + row.joints()
                + " " + Arrays.toString(row.weights());
    }

    private static void assertMorph(HeadlessOmo.Session session, MorphExpectation expected) {
        OMOFormat.MorphData key = session.data().shapeKeys().get("Lift");
        assertNotNull(key, "shape key Lift");
        boolean found = false;
        for (OMOFormat.MorphPart part : key.parts()) {
            PartMeshRebuilder.PartGeometry geometry = session.model().getPartManager().getPartGeometry(part.partId());
            assertNotNull(geometry, "shape-key part " + part.partId());
            int[] vertices = part.vertices();
            float[] deltas = part.deltas();
            for (int row = 0; row < vertices.length; row++) {
                float[] position = position(geometry.vertices(), vertices[row]);
                float[] delta = Arrays.copyOfRange(deltas, row * 3, row * 3 + 3);
                assertTrue(expected.part().equals(part.partId()) && closePosition(expected.position(), position)
                                && close(expected.delta(), delta),
                        "unexpected shape-key row at " + Arrays.toString(position)
                                + " with delta " + Arrays.toString(delta));
                found = true;
            }
        }
        assertTrue(found, "the shape key keeps its row");
    }
}
