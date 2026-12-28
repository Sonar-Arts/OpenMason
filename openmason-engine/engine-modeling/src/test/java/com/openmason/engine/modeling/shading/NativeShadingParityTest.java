package com.openmason.engine.modeling.shading;

import com.openmason.engine.format.omo.CendaNormals;
import com.openmason.engine.format.omo.CendaShadingStore;
import com.openmason.engine.format.omo.OMOFormat;
import com.openmason.engine.modeling.EditableModel;
import com.openmason.engine.modeling.core.NativeModel;
import com.openmason.engine.modeling.editable.EditableMeshSnapshot;
import com.openmason.engine.modeling.editable.RenderMesh;
import com.openmason.engine.modeling.parts.MeshRange;
import com.openmason.engine.modeling.parts.ModelPartDescriptor;
import com.openmason.engine.modeling.parts.PartShapeFactory;
import com.openmason.engine.modeling.parts.PartTransform;
import com.openmason.engine.modeling.topology.MeshEdge;
import com.openmason.engine.modeling.topology.MeshTopology;
import org.joml.Vector3f;
import org.junit.jupiter.api.BeforeAll;
import org.junit.jupiter.api.Test;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.Objects;
import java.util.Random;
import java.util.TreeSet;

import static org.junit.jupiter.api.Assertions.fail;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/** The native document's shading, against the frozen Java implementation, after the same random edits. */
class NativeShadingParityTest {

    @BeforeAll
    static void needsNative() {
        assumeTrue(NativeModel.isAvailable(), "native model editing unavailable");
        assumeTrue(CendaShadingStore.isAvailable(), "native shading unavailable");
    }

    @Test
    void nativeShadingMatchesFrozenJavaBitForBit() {
        for (long seed : new long[] {1L, 0x5eedL, 0x195L}) runSeed(seed);
    }

    private static void runSeed(long seed) {
        World world = new World(seed);
        check(world, seed, "init", false);
        for (int step = 0; step < 60; step++) {
            Random random = world.random;
            switch (random.nextInt(19)) {
                case 0 -> {
                    int[] faces = randomFaces(world.model, random);
                    float offset = 0.05f + random.nextFloat() * 0.35f;
                    world.edit(() -> world.model.extrudeFaces(faces, offset));
                }
                case 1 -> {
                    int[] faces = randomFaces(world.model, random);
                    float amount = 0.01f + random.nextFloat() * 0.08f;
                    world.edit(() -> world.model.insetFaces(faces, amount));
                }
                case 2 -> {
                    int face = randomFace(world.model, random);
                    if (face >= 0) world.edit(() -> world.model.deleteFace(face));
                }
                case 3 -> {
                    MeshEdge edge = randomEdge(world.model, random);
                    if (edge != null) {
                        float t = 0.2f + random.nextFloat() * 0.6f;
                        world.edit(() -> world.model.subdivideEdgeAtParameter(edge.vertexA(), edge.vertexB(), t));
                    }
                }
                case 4 -> {
                    MeshEdge edge = randomEdge(world.model, random);
                    if (edge != null) {
                        int keep = edge.vertexA(), drop = edge.vertexB();
                        world.edit(() -> world.model.mergeVertices(keep, new int[] {drop}));
                    }
                }
                case 5 -> {
                    int[] faces = randomFaces(world.model, random);
                    float factor = 0.5f + random.nextFloat() * 1.5f;
                    world.edit(() -> world.model.scaleFaces(faces, factor, null));
                }
                case 6 -> drag(world, seed, Integer.toString(step));
                case 7 -> {
                    ModelPartDescriptor part = randomPart(world.model, random);
                    if (part != null) {
                        PartTransform moved = part.transform().withTranslation(
                            new Vector3f(random.nextFloat() - 0.5f, random.nextFloat() - 0.5f,
                                random.nextFloat() - 0.5f));
                        world.edit(() -> world.model.getPartManager().setPartTransform(part.id(), moved));
                    }
                }
                case 8 -> {
                    ModelPartDescriptor part = randomPart(world.model, random);
                    if (part != null) {
                        boolean visible = !part.visible();
                        world.edit(() -> world.model.getPartManager().setPartVisible(part.id(), visible));
                    }
                }
                case 9 -> {
                    if (!world.removed) {
                        ModelPartDescriptor part = randomPart(world.model, random);
                        if (part != null) {
                            world.edit(() -> world.model.getPartManager().removePart(part.id()));
                            world.removed = true;
                        }
                    }
                }
                case 10 -> world.edit(() -> world.saved =
                    new SnapshotPair(world.model.captureSnapshot(), world.frozen.capture()));
                case 11 -> {
                    if (world.saved != null) world.restore(world.saved);
                }
                case 12 -> {
                    int[] faces = randomFaces(world.model, random);
                    boolean smooth = random.nextBoolean();
                    world.edit(() -> {
                        world.model.getShading().setSmooth(faces, smooth);
                        world.frozen.setSmooth(faces, smooth);
                    });
                }
                case 13 -> {
                    List<String> keys = randomKeys(world.model, random);
                    boolean smooth = random.nextBoolean();
                    world.edit(() -> {
                        world.model.getShading().setSmoothAll(keys, smooth);
                        world.frozen.setSmoothAll(keys, smooth);
                    });
                }
                case 14 -> {
                    List<String> keys = randomKeys(world.model, random);
                    int[] faces = random.nextBoolean() ? null : randomFaces(world.model, random);
                    float degrees = random.nextBoolean() ? -1f : 5f + random.nextFloat() * 175f;
                    world.edit(() -> {
                        world.model.getShading().setAutoSmooth(keys, faces, degrees);
                        world.frozen.setAutoSmooth(keys, faces, degrees);
                    });
                }
                case 15 -> {
                    MeshEdge edge = randomEdge(world.model, random);
                    float[] edges = edge == null ? null : edgePositions(world.model, edge);
                    boolean sharp = random.nextBoolean();
                    List<String> keys = randomKeys(world.model, random);
                    if (edges != null) {
                        world.edit(() -> {
                            world.model.getShading().markSharp(keys, edges, sharp);
                            world.frozen.markSharp(keys, edges, sharp);
                        });
                    } else if (!sharp) {
                        world.edit(() -> {
                            world.model.getShading().clearAllSharp(keys);
                            world.frozen.clearAllSharp(keys);
                        });
                    }
                }
                case 16 -> {
                    List<String> keys = randomKeys(world.model, random);
                    world.edit(() -> {
                        world.model.getShading().clearAllSharp(keys);
                        world.frozen.clearAllSharp(keys);
                    });
                }
                case 17 -> {
                    List<String> keys = randomKeys(world.model, random);
                    int[] faces = random.nextBoolean() ? null : randomFaces(world.model, random);
                    world.edit(() -> {
                        world.model.getShading().clearCustomNormals(keys, faces);
                        world.frozen.clearCustomNormals(keys, faces);
                    });
                }
                case 18 -> directCustomNormals(world);
                default -> throw new AssertionError();
            }
            check(world, seed, Integer.toString(step), step % 10 == 0);
        }
    }

    private static final class World {
        final EditableModel model = new EditableModel();
        final FrozenModelShading frozen;
        final Random random;
        SnapshotPair saved;
        boolean removed;

        World(long seed) {
            random = new Random(seed);
            addPart("cube", PartShapeFactory.Shape.CUBE, 0f);
            addPart("cylinder", PartShapeFactory.Shape.CYLINDER, 3f);
            addPart("sphere", PartShapeFactory.Shape.SPHERE, 6f);
            frozen = new FrozenModelShading(() -> renderMesh(model), () -> frozenSpans(model));
            edit(() -> {
                model.getShading().setSmoothAll(null, true);
                frozen.setSmoothAll(null, true);
            });
        }

        private void addPart(String id, PartShapeFactory.Shape shape, float x) {
            model.getPartManager().addPartFromGeometry(id, id,
                PartShapeFactory.createGeometry(shape, id, new Vector3f(1, 1, 1)), new Vector3f());
            model.getPartManager().setPartTransform(id, new PartTransform(new Vector3f(), new Vector3f(x, 0, 0),
                new Vector3f(), new Vector3f(1, 1, 1)));
        }

        void edit(Runnable action) {
            frozen.beforeDerive();
            action.run();
            frozen.afterDerive();
        }

        void restore(SnapshotPair pair) {
            frozen.beforeDerive();
            model.restoreSnapshot(pair.nativeSnapshot());
            frozen.restore(pair.frozenSnapshot());
            frozen.afterDerive();
        }
    }

    private record SnapshotPair(EditableMeshSnapshot nativeSnapshot, FrozenModelShading.Snapshot frozenSnapshot) {
    }

    private record Span(String key, int start, int count) {
    }

    private static void drag(World world, long seed, String step) {
        int[] ids = vertexIds(world.model, world.random);
        if (ids.length == 0) return;
        for (int frame = 0; frame < 3; frame++) {
            float[] positions = new float[ids.length * 3];
            for (int i = 0; i < ids.length; i++) {
                Vector3f p = world.model.getUniqueVertexPosition(ids[i]);
                if (p == null) return;
                positions[i * 3] = p.x + (world.random.nextFloat() - 0.5f) * 0.08f;
                positions[i * 3 + 1] = p.y + (world.random.nextFloat() - 0.5f) * 0.08f;
                positions[i * 3 + 2] = p.z + (world.random.nextFloat() - 0.5f) * 0.08f;
            }
            world.model.moveVertices(ids, positions);
            check(world, seed, step + ".move" + frame, false);
        }
        world.model.commitVertexPositions();
        world.frozen.afterDerive();
    }

    private static void directCustomNormals(World world) {
        List<String> candidates = new ArrayList<>();
        for (String key : world.model.getShading().keys()) {
            if (world.model.getShading().existingStore(key) != null && world.frozen.existingStore(key) != null) {
                candidates.add(key);
            }
        }
        if (candidates.isEmpty()) return;
        String key = candidates.get(world.random.nextInt(candidates.size()));
        CendaShadingStore.Soup soup = soupFor(world.model, key);
        if (soup.vertexCount() == 0) return;
        int count = Math.min(soup.vertexCount(), 1 + world.random.nextInt(Math.min(4, soup.vertexCount())));
        int start = world.random.nextInt(soup.vertexCount());
        int[] vertices = new int[count];
        short[] oct = new short[count * 2];
        short[] a = CendaNormals.octEncode(new float[] {0.6f, 0.8f, 0f});
        short[] b = CendaNormals.octEncode(new float[] {0f, 0.6f, 0.8f});
        for (int i = 0; i < count; i++) {
            vertices[i] = (start + i) % soup.vertexCount();
            short[] encoded = i % 2 == 0 ? a : b;
            oct[i * 2] = encoded[0];
            oct[i * 2 + 1] = encoded[1];
        }
        world.frozen.beforeDerive();
        CendaShadingStore nativeStore = world.model.getShading().existingStore(key);
        CendaShadingStore frozenStore = world.frozen.existingStore(key);
        nativeStore.setCustomNormals(soup, vertices, oct);
        frozenStore.setCustomNormals(soup, vertices, oct);
        world.frozen.afterDerive();
    }

    private static void check(World world, long seed, String step, boolean savedLayout) {
        short[] nativeNormals = world.model.getCornerNormals();
        short[] frozenNormals = world.frozen.cornerNormals();
        if (!Arrays.equals(nativeNormals, frozenNormals)) {
            mismatch(seed, step, "cornerNormals", Arrays.toString(nativeNormals), Arrays.toString(frozenNormals));
        }
        List<ModelShading.Summary> nativeSummary = world.model.getShading().summary();
        List<FrozenModelShading.Summary> frozenSummary = world.frozen.summary();
        if (!sameSummary(nativeSummary, frozenSummary)) {
            mismatch(seed, step, "summary", nativeSummary, frozenSummary);
        }
        if (savedLayout) {
            OMOFormat.MeshData saved = world.model.toMeshData();
            List<OMOFormat.PartEntry> entries = partEntries(world.model, saved);
            OMOFormat.ShadingData nativeData = world.model.getShading().toSavedLayout(saved, entries);
            OMOFormat.ShadingData frozenData = world.frozen.toSavedLayout(saved, entries);
            if (!Objects.equals(nativeData, frozenData)) {
                mismatch(seed, step, "toSavedLayout", nativeData, frozenData);
            }
        }
    }

    private static boolean sameSummary(List<ModelShading.Summary> a, List<FrozenModelShading.Summary> b) {
        if (a.size() != b.size()) return false;
        for (int i = 0; i < a.size(); i++) {
            ModelShading.Summary x = a.get(i);
            FrozenModelShading.Summary y = b.get(i);
            if (!x.key().equals(y.key()) || x.faces() != y.faces() || x.smoothFaces() != y.smoothFaces()
                    || x.sharpEdges() != y.sharpEdges() || x.customNormals() != y.customNormals()
                    || Float.compare(x.autoSmoothDegrees(), y.autoSmoothDegrees()) != 0) {
                return false;
            }
        }
        return true;
    }

    private static void mismatch(long seed, String step, String what, Object nativeValue, Object frozenValue) {
        String message = "seed " + seed + ", step " + step + ": " + what + "\nnative: " + nativeValue
            + "\nfrozen: " + frozenValue;
        System.err.println(message);
        fail(message);
    }

    private static RenderMesh renderMesh(EditableModel model) {
        OMOFormat.MeshData data = model.toMeshData();
        if (data == null) return null;
        return new RenderMesh(data.vertices(), data.texCoords(), data.indices(), data.triangleToFaceId(),
            new int[0], new int[0][]);
    }

    private static List<FrozenModelShading.PartSpan> frozenSpans(EditableModel model) {
        List<FrozenModelShading.PartSpan> out = new ArrayList<>();
        for (ModelPartDescriptor part : model.getPartManager().getAllParts()) {
            MeshRange range = part.meshRange();
            if (range != null) {
                out.add(new FrozenModelShading.PartSpan(part.id(), range.faceStart(), range.faceCount()));
            }
        }
        return out;
    }

    private static List<Span> spans(EditableModel model) {
        List<Span> out = new ArrayList<>();
        for (ModelPartDescriptor part : model.getPartManager().getAllParts()) {
            MeshRange range = part.meshRange();
            if (range != null) out.add(new Span(part.id(), range.faceStart(), range.faceCount()));
        }
        out.sort((a, b) -> Integer.compare(a.start(), b.start()));
        return out;
    }

    private static Span owner(List<Span> spans, int face) {
        Span best = null;
        for (Span span : spans) {
            if (span.start() > face) break;
            if (best == null || span.start() > best.start() || span.count() > 0) best = span;
        }
        return best;
    }

    /** The same part-local soup layout that the frozen implementation slices for one key. */
    private static CendaShadingStore.Soup soupFor(EditableModel model, String key) {
        RenderMesh mesh = renderMesh(model);
        if (mesh == null) return new CendaShadingStore.Soup(new float[0], new int[0], new int[0]);
        List<Span> spans = spans(model);
        int corners = mesh.cornerCount();
        String[] cornerKey = new String[corners];
        String[] triangleKey = new String[mesh.triangleCount()];
        int[] triangleFace = new int[mesh.triangleCount()];
        int[] triangleToFace = mesh.triangleToFaceId();
        int[] indices = mesh.indices();
        for (int t = 0; t < mesh.triangleCount(); t++) {
            int face = triangleToFace[t];
            Span owner = owner(spans, face);
            String ownerKey = owner == null ? ModelShading.UNOWNED : owner.key();
            triangleKey[t] = ownerKey;
            triangleFace[t] = owner == null ? face : face - owner.start();
            for (int c = 0; c < 3; c++) {
                int corner = indices[t * 3 + c];
                if (cornerKey[corner] == null) cornerKey[corner] = ownerKey;
            }
        }
        int cornerCount = 0;
        for (String corner : cornerKey) if (key.equals(corner)) cornerCount++;
        float[] positions = new float[cornerCount * 3];
        int[] local = new int[corners];
        Arrays.fill(local, -1);
        int cursor = 0;
        for (int corner = 0; corner < corners; corner++) {
            if (!key.equals(cornerKey[corner])) continue;
            local[corner] = cursor;
            System.arraycopy(mesh.vertices(), corner * 3, positions, cursor * 3, 3);
            cursor++;
        }
        int triangleCount = 0;
        for (String triangle : triangleKey) if (key.equals(triangle)) triangleCount++;
        int[] localIndices = new int[triangleCount * 3];
        int[] localFaces = new int[triangleCount];
        cursor = 0;
        for (int t = 0; t < mesh.triangleCount(); t++) {
            if (!key.equals(triangleKey[t])) continue;
            for (int c = 0; c < 3; c++) localIndices[cursor * 3 + c] = local[indices[t * 3 + c]];
            localFaces[cursor] = triangleFace[t];
            cursor++;
        }
        return new CendaShadingStore.Soup(positions, localIndices, localFaces);
    }

    private static List<OMOFormat.PartEntry> partEntries(EditableModel model, OMOFormat.MeshData saved) {
        if (saved == null) return List.of();
        List<ModelPartDescriptor> parts = model.getPartManager().getAllParts();
        int[][] spans = savedSpans(parts, saved);
        List<OMOFormat.PartEntry> out = new ArrayList<>();
        for (int i = 0; i < parts.size(); i++) {
            ModelPartDescriptor part = parts.get(i);
            MeshRange range = part.meshRange();
            PartTransform t = part.transform();
            int[] span = spans[i];
            out.add(new OMOFormat.PartEntry(part.id(), part.name(),
                t.origin().x, t.origin().y, t.origin().z,
                t.position().x, t.position().y, t.position().z,
                t.rotation().x, t.rotation().y, t.rotation().z,
                t.scale().x, t.scale().y, t.scale().z,
                span[0], span[1], span[2], span[3],
                range != null ? range.faceStart() : 0, range != null ? range.faceCount() : 0,
                part.visible(), part.locked(), part.parentId(), part.boneId()));
        }
        return out;
    }

    /** Vertex/index spans in the exact arrays being written, not the part manager's soup ranges. */
    private static int[][] savedSpans(List<ModelPartDescriptor> parts, OMOFormat.MeshData saved) {
        int[][] spans = new int[parts.size()][4];
        int[] triToFace = saved.triangleToFaceId();
        int[] indices = saved.indices();
        if (triToFace == null || indices == null) {
            for (int i = 0; i < parts.size(); i++) {
                MeshRange r = parts.get(i).meshRange();
                if (r != null) spans[i] = new int[] {r.vertexStart(), r.vertexCount(), r.indexStart(), r.indexCount()};
            }
            return spans;
        }
        int triangleCount = Math.min(triToFace.length, indices.length / 3);
        for (int i = 0; i < parts.size(); i++) {
            MeshRange range = parts.get(i).meshRange();
            if (range == null || range.faceCount() == 0) continue;
            int faceStart = range.faceStart(), faceEnd = faceStart + range.faceCount();
            int triFirst = -1, triLast = -1;
            int minVertex = Integer.MAX_VALUE, maxVertex = -1;
            for (int tri = 0; tri < triangleCount; tri++) {
                int face = triToFace[tri];
                if (face < faceStart || face >= faceEnd) continue;
                if (triFirst < 0) triFirst = tri;
                triLast = tri;
                for (int c = 0; c < 3; c++) {
                    int vertex = indices[tri * 3 + c];
                    minVertex = Math.min(minVertex, vertex);
                    maxVertex = Math.max(maxVertex, vertex);
                }
            }
            if (triFirst < 0) continue;
            spans[i] = new int[] {minVertex, maxVertex - minVertex + 1, triFirst * 3, (triLast - triFirst + 1) * 3};
        }
        return spans;
    }

    private static int[] randomFaces(EditableModel model, Random random) {
        int[] all = faces(model);
        if (all.length == 0) return new int[0];
        int count = 1 + random.nextInt(Math.min(3, all.length));
        int[] out = all.clone();
        for (int i = 0; i < count; i++) {
            int j = i + random.nextInt(out.length - i);
            int swap = out[i];
            out[i] = out[j];
            out[j] = swap;
        }
        return Arrays.copyOf(out, count);
    }

    private static int randomFace(EditableModel model, Random random) {
        int[] faces = faces(model);
        return faces.length == 0 ? -1 : faces[random.nextInt(faces.length)];
    }

    private static int[] faces(EditableModel model) {
        int[] mapping = model.getTriangleToFaceMapping();
        if (mapping == null) return new int[0];
        TreeSet<Integer> unique = new TreeSet<>();
        for (int face : mapping) unique.add(face);
        return unique.stream().mapToInt(Integer::intValue).toArray();
    }

    private static MeshEdge randomEdge(EditableModel model, Random random) {
        MeshTopology topology = model.getTopology();
        if (topology == null || topology.getEdgeCount() == 0) return null;
        return topology.getEdge(random.nextInt(topology.getEdgeCount()));
    }

    private static float[] edgePositions(EditableModel model, MeshEdge edge) {
        Vector3f a = model.getUniqueVertexPosition(edge.vertexA());
        Vector3f b = model.getUniqueVertexPosition(edge.vertexB());
        if (a == null || b == null) return null;
        return new float[] {a.x, a.y, a.z, b.x, b.y, b.z};
    }

    private static int[] vertexIds(EditableModel model, Random random) {
        float[] positions = model.getAllUniqueVertexPositions();
        if (positions == null || positions.length == 0) return new int[0];
        int count = Math.min(3, positions.length / 3);
        int[] out = new int[count];
        for (int i = 0; i < count; i++) out[i] = random.nextInt(positions.length / 3);
        return out;
    }

    private static ModelPartDescriptor randomPart(EditableModel model, Random random) {
        List<ModelPartDescriptor> parts = model.getPartManager().getAllParts();
        return parts.isEmpty() ? null : parts.get(random.nextInt(parts.size()));
    }

    private static List<String> randomKeys(EditableModel model, Random random) {
        List<String> ids = model.getPartManager().getAllParts().stream().map(ModelPartDescriptor::id).toList();
        if (ids.isEmpty() || random.nextBoolean()) return null;
        List<String> out = new ArrayList<>();
        for (String id : ids) if (random.nextBoolean()) out.add(id);
        return out;
    }
}
