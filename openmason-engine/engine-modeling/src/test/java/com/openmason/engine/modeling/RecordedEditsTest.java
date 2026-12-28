package com.openmason.engine.modeling;

import com.openmason.engine.modeling.core.NativeModel;
import com.openmason.engine.modeling.editable.EditableMeshSnapshot;
import com.openmason.engine.modeling.parts.ModelPartDescriptor;
import com.openmason.engine.modeling.parts.ModelPartManager;
import com.openmason.engine.modeling.parts.PartMeshRebuilder.PartGeometry;
import com.openmason.engine.modeling.parts.PartTransform;
import com.openmason.engine.modeling.uv.FaceTextureMapping;
import com.openmason.engine.modeling.uv.MaterialDefinition;
import org.joml.Vector3f;
import org.junit.jupiter.api.Test;

import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.HashMap;
import java.util.HashSet;
import java.util.Map;
import java.util.Scanner;
import java.util.Set;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertTrue;

/**
 * Edits recorded from the Java editing core before it became native (OpenMason #6), replayed through {@link EditableModel}:
 * after each the model is bit for bit what it was then. Ctest {@code model_edit} replays the same file through the C ABI.
 * Format: {@code cenda/tests/fixtures/model_edit/README.md}.
 */
class RecordedEditsTest {

    private static final Path RECORDING = Path.of("../cenda/tests/fixtures/model_edit");

    /** The primitives as they were when the edits were recorded, by number and size. */
    private final Map<String, PartGeometry> shapes = new HashMap<>();
    private EditableModel model;
    private EditableMeshSnapshot snapshot;

    @Test
    void everyEditEndsWhereTheJavaCoreEnded() throws IOException {
        for (String line : Files.readAllLines(RECORDING.resolve("java_shapes.txt"))) {
            String[] sides = line.split(" = ");
            Scanner a = new Scanner(sides[1]);
            int vertices = a.nextInt();
            float[] positions = floats(a, vertices * 3);
            float[] uvs = floats(a, vertices * 2);
            int triangles = a.nextInt();
            shapes.put(sides[0], PartGeometry.of(positions, uvs, ints(a, triangles * 3), ints(a, triangles)));
        }
        int number = 0;
        int edits = 0;
        for (String line : Files.readAllLines(RECORDING.resolve("java_edits.txt"))) {
            number++;
            if (line.isEmpty() || line.startsWith("#")) continue;
            if (line.equals("model")) {
                model = new EditableModel() {
                    @Override
                    NativeModel newDocument() {
                        return NativeModel.whoseEditsStay(); // as it was when they were recorded
                    }
                };
                snapshot = null;
                continue;
            }
            String[] sides = line.split(" = ");
            replay(new Scanner(sides[0]));
            assertEquals(sides[1], digest(), "java_edits.txt:" + number + ": " + line);
            assertOnePolygonPerFace("line " + number);
            edits++;
        }
        assertTrue(edits > 400);
    }

    private void replay(Scanner a) {
        ModelPartManager parts = model.getPartManager();
        switch (a.next()) {
            case "part" -> {
                String id = a.next();
                PartGeometry shape = shapes.get(String.join(" ", a.next(), a.next(), a.next(), a.next()));
                parts.addPartFromGeometry(id, "P" + id.substring(1), shape, vector(a));
            }
            case "remove" -> parts.removePart(part(a.nextInt()).id());
            case "place" -> parts.setPartTransform(part(a.nextInt()).id(), new PartTransform(vector(a), vector(a), vector(a), vector(a)));
            case "attach" -> parts.setPartParent(part(a.nextInt()).id(), part(a.nextInt()).id());
            case "show" -> parts.setPartVisible(part(a.nextInt()).id(), a.nextInt() == 1);
            case "vertex" -> {
                String id = part(a.nextInt()).id();
                int vertex = a.nextInt();
                Vector3f p = vector(a);
                parts.updatePartVertex(id, vertex, p.x, p.y, p.z);
            }
            case "hold" -> parts.beginTransformInteraction();
            case "release" -> parts.endTransformInteraction();
            case "move" -> {
                int n = a.nextInt();
                model.moveVertices(ints(a, n), floats(a, 3 * n));
            }
            case "commit" -> model.commitVertexPositions();
            case "subdivide" -> model.subdivideEdgeAtParameter(a.nextInt(), a.nextInt(), number(a));
            case "split" -> model.insertEdgeBetweenVertices(a.nextInt(), a.nextInt());
            case "delete" -> model.deleteFace(a.nextInt());
            case "create" -> model.createFaceFromVertices(ints(a, 4));
            case "merge" -> model.mergeVertices(a.nextInt(), ints(a, 2));
            case "scale" -> model.scaleFaces(ints(a, 2), number(a), null);
            case "inset" -> model.insetFaces(ints(a, 2), number(a));
            case "extrude" -> model.extrudeFaces(ints(a, 2), number(a));
            case "map" -> {
                int face = a.nextInt();
                int material = a.nextInt();
                FaceTextureMapping.UVRotation turn = FaceTextureMapping.UVRotation.fromDegrees(a.nextInt());
                boolean own = a.nextInt() == 1;
                float[] r = floats(a, 4);
                model.getFaceTextureManager().registerMaterial(new MaterialDefinition(material, "M", 0,
                    MaterialDefinition.RenderLayer.OPAQUE, MaterialDefinition.MaterialProperties.NONE));
                model.getFaceTextureManager().setFaceMapping(new FaceTextureMapping(face, material,
                    new FaceTextureMapping.UVRegion(r[0], r[1], r[2], r[3]), turn, true, own));
                model.refreshUVs();
            }
            case "capture" -> snapshot = model.captureSnapshot();
            case "restore" -> model.restoreSnapshot(snapshot);
            case "take" -> parts.syncPartVerticesFromWorldPos(ints(a, 2), floats(a, 6));
            default -> throw new AssertionError("unknown edit");
        }
    }

    private ModelPartDescriptor part(int place) {
        return model.getPartManager().getAllParts().get(place);
    }

    private static float number(Scanner a) {
        return Float.intBitsToFloat(Integer.parseUnsignedInt(a.next(), 16));
    }

    private static float[] floats(Scanner a, int n) {
        float[] out = new float[n];
        for (int i = 0; i < n; i++) out[i] = number(a);
        return out;
    }

    private static int[] ints(Scanner a, int n) {
        int[] out = new int[n];
        for (int i = 0; i < n; i++) out[i] = a.nextInt();
        return out;
    }

    private static Vector3f vector(Scanner a) {
        return new Vector3f(floats(a, 3));
    }

    /** One face id is one simple polygon, cut into two triangles less than it has corners. */
    private void assertOnePolygonPerFace(String what) {
        var topology = model.getTopology();
        if (topology == null) return;
        int[] triangles = new int[topology.getFaceCount()];
        for (int face : model.getTriangleToFaceMapping()) triangles[face]++;
        for (int face = 0; face < triangles.length; face++) {
            if (topology.getFace(face) == null) {
                assertEquals(0, triangles[face], what);
                continue;
            }
            Set<Integer> loop = new HashSet<>();
            for (int v : topology.getFace(face).vertexIndices()) assertTrue(loop.add(v), what + ": face " + face);
            assertEquals(loop.size() - 2, triangles[face], what + ": face " + face);
        }
    }

    // ── The digest ──────────────────────────────────────────────────────────

    private long hash;

    private String digest() {
        hash = 0xcbf29ce484222325L;
        add(model.getAllUniqueVertexPositions());
        add(model.getAllMeshVertexPositions());
        add(model.getTexCoords());
        add(model.getIndices());
        add(model.getTriangleToFaceMapping());
        var mappings = model.getFaceTextureManager().getAllMappings();
        add(mappings.size());
        for (FaceTextureMapping m : mappings) {
            add(m.faceId());
            add(m.materialId());
            add(new float[] {m.uvRegion().u0(), m.uvRegion().v0(), m.uvRegion().u1(), m.uvRegion().v1()});
            add(m.uvRotation().degrees());
            add(m.autoResize() ? 1 : 0);
            add(m.authoredUVs() ? 1 : 0);
        }
        for (ModelPartDescriptor p : model.getPartManager().getAllParts()) {
            var r = p.meshRange();
            add(new int[] {r.vertexStart(), r.vertexCount(), r.indexStart(), r.indexCount(), r.faceStart(), r.faceCount()});
            add(model.getPartManager().getPartGeometry(p.id()).vertices());
        }
        return String.format("%016x", hash);
    }

    private void add(int word) {
        for (int i = 0; i < 32; i += 8) hash = (hash ^ (word >>> i & 0xff)) * 0x100000001b3L;
    }

    private void add(int[] words) {
        add(words == null ? 0 : words.length);
        if (words != null) for (int w : words) add(w);
    }

    private void add(float[] words) {
        add(words == null ? 0 : words.length);
        if (words != null) for (float w : words) add(Float.floatToIntBits(w));
    }
}
