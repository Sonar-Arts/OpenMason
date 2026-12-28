package com.openmason.main.systems.rendering.model.io.omo;

import com.openmason.engine.format.omo.CendaShadingStore;
import com.openmason.engine.format.omo.OmoDocument;
import com.openmason.engine.modeling.core.NativeModel;
import com.openmason.engine.modeling.parts.MeshRange;
import com.openmason.engine.modeling.parts.ModelPartDescriptor;
import com.openmason.engine.modeling.parts.ModelPartManager;
import com.openmason.engine.modeling.parts.PartShapeFactory;
import com.openmason.engine.modeling.parts.PartTransform;
import com.openmason.engine.modeling.uv.FaceTextureMapping;
import com.openmason.engine.modeling.uv.MaterialDefinition;
import com.openmason.engine.rendering.viewer.transform.TransformState;
import com.openmason.engine.rig.CendaRig;
import org.joml.Vector3f;
import org.junit.jupiter.api.BeforeAll;
import org.junit.jupiter.api.Tag;
import org.junit.jupiter.api.Test;
import org.junit.jupiter.api.io.TempDir;

import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.Locale;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertNotNull;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/**
 * The model workspace's edits as files for the C++ Model workspace. Record with
 * {@code -Dopenmason.meshes.record=true}; otherwise replay the recorded steps and compare manifests.
 */
@Tag("regression")
class MeshStepsFixtureTest {

    private static final Path FILES = Path.of("../openmason-engine/cenda/tests/fixtures/editor/meshes");
    private static final List<String> CASES = List.of("shapes", "topology", "textures", "shading");

    @TempDir
    Path tmp;

    @BeforeAll
    static void needsNative() {
        assumeTrue(NativeModel.isAvailable(), "native model editing unavailable");
        assumeTrue(CendaRig.isAvailable(), () -> "native rig unavailable: " + CendaRig.unavailableReason());
        assumeTrue(CendaShadingStore.isAvailable(),
                () -> "native shading unavailable: " + CendaShadingStore.unavailableReason());
    }

    @Test
    void filesAreWhatThisEditorWrites() throws Exception {
        if (Boolean.getBoolean("openmason.meshes.record")) {
            recordStart();
            for (String name : CASES) recordCase(name);
        } else {
            for (String name : CASES) replayCase(name);
        }
    }

    private void recordStart() throws IOException {
        Files.createDirectories(FILES);
        Path texture = tmp.resolve("texture.omt");
        Files.write(texture, new byte[]{1, 2, 3, 4});
        HeadlessOmo.Session session = HeadlessOmo.create("MeshSteps", texture);
        ModelPartManager parts = session.model().getPartManager();
        startCube(parts, "first", "First", 0);
        startCube(parts, "second", "Second", 2);
        Path start = tmp.resolve("start.omo");
        HeadlessOmo.save(session, start);
        Files.copy(start, FILES.resolve("start.omo"), StandardCopyOption.REPLACE_EXISTING);
    }

    private static void startCube(ModelPartManager parts, String id, String name, float x) {
        ModelPartDescriptor added = parts.addPartFromGeometry(id, name,
                PartShapeFactory.createGeometry(PartShapeFactory.Shape.CUBE, id, new Vector3f(1, 1, 1)),
                new Vector3f());
        assertNotNull(added);
        if (x != 0) {
            parts.setPartTransform(id, new PartTransform(new Vector3f(), new Vector3f(x, 0, 0),
                    new Vector3f(), new Vector3f(1, 1, 1)));
        }
    }

    private void recordCase(String name) throws IOException {
        HeadlessOmo.Session session = HeadlessOmo.open(tmp.resolve("start.omo"));
        List<String> lines = new ArrayList<>();
        lines.add("open start.omo");
        Recorder recorder = new Recorder(session, lines, FILES, name);
        switch (name) {
            case "shapes" -> shapes(recorder);
            case "topology" -> topology(recorder);
            case "textures" -> textures(recorder);
            case "shading" -> shading(recorder);
            default -> throw new AssertionError(name);
        }
        recorder.finish();
    }

    private void replayCase(String name) throws IOException {
        HeadlessOmo.Session session = null;
        int saves = 0;
        for (String line : Files.readAllLines(FILES.resolve(name + ".steps"))) {
            if (line.isBlank()) continue;
            String[] at = line.split(" ");
            if (at[0].equals("open")) {
                session = HeadlessOmo.open(FILES.resolve(at[1]));
            } else if (at[0].equals("save")) {
                assertNotNull(session);
                Path actual = tmp.resolve(at[1]);
                HeadlessOmo.save(session, actual);
                assertEquals(manifest(FILES.resolve(at[1])), manifest(actual), name + " " + line);
                saves++;
            } else {
                assertNotNull(session);
                applyLine(session, line, false);
            }
        }
        assertTrue(saves > 0, name + " has no save");
    }

    private static String manifest(Path file) throws IOException {
        try (OmoDocument document = OmoDocument.read(Files.readAllBytes(file))) {
            return document.manifest();
        }
    }

    // ------------------------------------------------------------------------------------------------
    // The four recordings. Every choice comes from the current model; no random selection is used.

    private static void shapes(Recorder r) {
        model(r, 1.25f, -0.5f, 2, 10, 20, 30, 1.1f, 0.9f, 1.2f);
        add(r, PartShapeFactory.Shape.CUBE, "cube", 0.4f, 0.4f, 0.4f);
        add(r, PartShapeFactory.Shape.PYRAMID, "pyramid", 0.3f, 0.5f, 0.3f);
        add(r, PartShapeFactory.Shape.PANE, "pane", 0.6f, 0.05f, 0.4f);
        add(r, PartShapeFactory.Shape.SPRITE, "sprite", 0.2f, 0.3f, 0.02f);
        add(r, PartShapeFactory.Shape.CYLINDER, "cylinder", 0.25f, 0.5f, 0.25f);
        add(r, PartShapeFactory.Shape.CONE, "cone", 0.3f, 0.4f, 0.3f);
        add(r, PartShapeFactory.Shape.SPHERE, "sphere", 0.3f, 0.3f, 0.3f);
        add(r, PartShapeFactory.Shape.HEMISPHERE, "hemisphere", 0.3f, 0.2f, 0.3f);
        add(r, PartShapeFactory.Shape.WEDGE, "wedge", 0.4f, 0.3f, 0.3f);
        add(r, PartShapeFactory.Shape.TORUS, "torus", 0.4f, 0.2f, 0.4f);
        add(r, PartShapeFactory.Shape.CROSS, "cross", 0.4f, 0.4f, 0.02f);

        transform(r, placeOf(r.session, "cube"), 0.1f, 0.2f, 0.3f, 1, 2, 3, 15, 25, 35, 1.2f, 0.8f, 1.1f);
        transform(r, placeOf(r.session, "pyramid"), 0, 0, 0, -1, 0.5f, 2, 0, 45, 0, 1, 1, 1);
        transform(r, placeOf(r.session, "pane"), 0, 0, 0, 0, 1, -2, 90, 0, 0, 1, 1, 1);
        transform(r, placeOf(r.session, "sprite"), 0, 0, 0, 2, 1, 0, 0, 90, 0, 1, 1, 1);
        int cube = placeOf(r.session, "cube");
        int pyramid = placeOf(r.session, "pyramid");
        parent(r, pyramid, cube);
        parent(r, placeOf(r.session, "pane"), pyramid);
        show(r, cube, false);
        show(r, cube, true);

        int cylinder = placeOf(r.session, "cylinder");
        int duplicate = duplicate(r, cylinder);
        transform(r, duplicate, 0, 0, 0, 3, 0, 0, 0, 0, 0, 1, 1, 1);
        lock(r, duplicate, true);
        lock(r, duplicate, false);
        merge(r, List.of(cylinder, duplicate), "Merged");
        remove(r, placeOf(r.session, "first"));
        int second = placeOf(r.session, "second");
        rename(r, second, "Renamed");
        show(r, second, false);
        show(r, second, true);
        transform(r, r.session.model().getPartManager().getPartCount() - 1,
                0, 0, 0, -2, 1, 0, 0, 15, 0, 1, 1, 1);
        model(r, -1, 0.25f, 0.5f, -10, -20, -30, 0.8f, 1.1f, 0.9f);
        rename(r, placeOf(r.session, "second"), "SecondAgain");
    }

    private static void topology(Recorder r) {
        model(r, 0.5f, 0, 1, 0, 15, 0, 1, 1, 1);
        add(r, PartShapeFactory.Shape.CUBE, "extra-two", 0.5f, 0.5f, 0.5f);
        add(r, PartShapeFactory.Shape.CUBE, "extra-three", 0.5f, 0.5f, 0.5f);
        transform(r, 0, 0, 0, 0, 0.5f, 0, 0, 0, 0, 0, 1, 1, 1);
        transform(r, 1, 0, 0, 0, 2, 0, 0, 0, 0, 0, 1, 1, 1);
        transform(r, placeOf(r.session, "extra-two"), 0, 0, 0, 4, 0, 0, 0, 0, 0, 1, 1, 1);
        transform(r, placeOf(r.session, "extra-three"), 0, 0, 0, 6, 0, 0, 0, 0, 0, 1, 1, 1);

        extrude(r, firstFace(r.session, 0), 0.35f);
        inset(r, firstFace(r.session, 0), 0.1f);
        subdivide(r, firstQuad(r.session, 0));
        split(r, firstQuad(r.session, 0));
        deleteAndCreate(r, 0, 0);
        transform(r, 1, 0, 0, 0, 2.5f, 0, 0, 0, 20, 0, 1, 1, 1);
        mergeVertices(r, firstQuad(r.session, 1));
        scale(r, firstFace(r.session, 0), 1.25f);
        drag(r, 0);

        int two = placeOf(r.session, "extra-two");
        extrude(r, firstFace(r.session, two), 0.2f);
        inset(r, firstFace(r.session, two), 0.05f);
        subdivide(r, firstQuad(r.session, two));
        split(r, firstQuad(r.session, two));
        deleteAndCreate(r, two, 0);
        transform(r, two, 0, 0, 0, 4.5f, 0.5f, 0, 0, 10, 0, 1, 1, 1);
        mergeVertices(r, firstQuad(r.session, 0));
        drag(r, two);
        scale(r, firstFace(r.session, two), 0.8f);

        int three = placeOf(r.session, "extra-three");
        extrude(r, firstFace(r.session, three), 0.25f);
        inset(r, firstFace(r.session, three), 0.075f);
        subdivide(r, firstQuad(r.session, three));
        split(r, firstQuad(r.session, three));
        deleteAndCreate(r, three, 0);
        transform(r, three, 0, 0, 0, 6.5f, -0.5f, 0, 0, -15, 0, 1, 1, 1);
        drag(r, 1);
        model(r, 0, 0, 0, 0, 0, 0, 1, 1, 1);
        extrude(r, firstFace(r.session, three), 0.15f);
    }

    private static void textures(Recorder r) {
        model(r, 0.25f, 0, 0.5f, 0, 0, 0, 1, 1, 1);
        transform(r, 0, 0, 0, 0, 0.5f, 0, 0, 0, 0, 0, 1, 1, 1);
        transform(r, 1, 0, 0, 0, 2, 0, 0, 0, 0, 0, 1, 1, 1);
        material(r, 101, "Paint", "OPAQUE", false, "ff804020", 0.8f, 0.2f, 0.1f, 1);
        material(r, 102, "Glaze", "CUTOUT", true, "ff2040ff", 0.1f, 0.3f, 0.9f, 0.75f);
        map(r, firstFace(r.session, 0), 101, 0.1f, 0.2f, 0.7f, 0.8f, 90, false);
        map(r, faceIds(r.session, 0).get(1), 102, 0, 0, 0.5f, 0.5f, 180, true);
        map(r, faceIds(r.session, 0).get(2), 101, 0.2f, 0.1f, 0.9f, 0.6f, 270, false);
        whole(r, faceIds(r.session, 1).subList(0, 3), 101);
        map(r, firstFace(r.session, 1), 102, 0.25f, 0.25f, 0.75f, 0.75f, 90, false);
        unmap(r, faceIds(r.session, 1).get(1));

        extrude(r, firstFace(r.session, 0), 0.3f);
        inset(r, faceIds(r.session, 0).get(1), 0.08f);
        map(r, firstFace(r.session, 0), 101, 0.05f, 0.15f, 0.65f, 0.85f, 0, true);
        deleteAndCreate(r, 0, 102);
        subdivide(r, firstQuad(r.session, 1));
        split(r, firstQuad(r.session, 1));
        scale(r, firstFace(r.session, 0), 1.15f);
        drag(r, 1);
        transform(r, 0, 0, 0, 0, 1, 0.5f, 0, 0, 10, 0, 1, 1, 1);

        add(r, PartShapeFactory.Shape.CUBE, "texture-extra", 0.5f, 0.5f, 0.5f);
        int extra = placeOf(r.session, "texture-extra");
        whole(r, faceIds(r.session, extra), 102);
        map(r, firstFace(r.session, extra), 101, 0.1f, 0.1f, 0.6f, 0.6f, 180, false);
        extrude(r, firstFace(r.session, extra), 0.2f);
        inset(r, firstFace(r.session, extra), 0.04f);
        transform(r, extra, 0, 0, 0, 4, 0, 0, 0, 0, 0, 1, 1, 1);
        show(r, 1, false);
        show(r, 1, true);
        model(r, 1, 0.5f, 0, 0, 30, 0, 1, 1, 1);
        int duplicate = duplicate(r, extra);
        transform(r, duplicate, 0, 0, 0, 5, 0, 0, 0, 0, 0, 1, 1, 1);
        merge(r, List.of(extra, duplicate), "TexturedMerge");
        remove(r, placeOf(r.session, "first"));
        rename(r, placeOf(r.session, "second"), "TexturedSecond");
        int last = r.session.model().getPartManager().getPartCount() - 1;
        map(r, firstFace(r.session, last), 102, 0.2f, 0.2f, 0.8f, 0.8f, 90, true);
        transform(r, last, 0, 0, 0, 6, 0, 0, 0, 0, 0, 1, 1, 1);
    }

    private static void shading(Recorder r) {
        model(r, 0, 0, 0.5f, 0, 0, 0, 1, 1, 1);
        add(r, PartShapeFactory.Shape.CUBE, "shade-extra", 0.5f, 0.5f, 0.5f);
        shade(r, 0, 0, 2, true);
        shade(r, 0, 2, 2, false);
        autoSmooth(r, 0, firstFace(r.session, 0), 30);
        sharp(r, 0);
        clearSharp(r, 0);
        sharp(r, 0);
        transform(r, 1, 0, 0, 0, 2, 0, 0, 0, 0, 0, 1, 1, 1);

        extrude(r, firstFace(r.session, 0), 0.3f);
        inset(r, firstFace(r.session, 0), 0.08f);
        subdivide(r, firstQuad(r.session, 0));
        split(r, firstQuad(r.session, 0));
        deleteAndCreate(r, 0, 0);
        transform(r, 0, 0, 0, 0, 1, 0, 0, 0, 15, 0, 1, 1, 1);
        mergeVertices(r, firstQuad(r.session, 1));
        drag(r, 0);
        scale(r, firstFace(r.session, 0), 1.2f);

        int extra = placeOf(r.session, "shade-extra");
        transform(r, extra, 0, 0, 0, 4, 0, 0, 0, 0, 0, 1, 1, 1);
        extrude(r, firstFace(r.session, extra), 0.2f);
        inset(r, firstFace(r.session, extra), 0.05f);
        autoSmooth(r, extra, firstFace(r.session, extra), 45);
        sharp(r, extra);
        transform(r, extra, 0, 0, 0, 4.5f, 0.5f, 0, 0, 10, 0, 1, 1, 1);
        deleteAndCreate(r, extra, 0);
        subdivide(r, firstQuad(r.session, 0));
        split(r, firstQuad(r.session, extra));
        drag(r, extra);
        shade(r, 0, 0, 1, false);
        shade(r, extra, 0, 1, true);
        model(r, 0.5f, 0, 0, 0, 45, 0, 1, 1, 1);
        extrude(r, firstFace(r.session, extra), 0.15f);
    }

    // ------------------------------------------------------------------------------------------------
    // Recording helpers. A line is also the input of the replay above.

    private static final class Recorder {
        private final HeadlessOmo.Session session;
        private final List<String> lines;
        private final Path out;
        private final String name;
        private int edits;
        private int lastSaved = -1;

        private Recorder(HeadlessOmo.Session session, List<String> lines, Path out, String name) {
            this.session = session;
            this.lines = lines;
            this.out = out;
            this.name = name;
        }

        private String line(String text) throws IOException {
            String actual = applyLine(session, text, true);
            lines.add(actual);
            edits++;
            if (edits % 8 == 0) save();
            return actual;
        }

        private void save() throws IOException {
            if (lastSaved == edits) return;
            String file = name + "-" + edits + ".omo";
            HeadlessOmo.save(session, out.resolve(file));
            lines.add("save " + file);
            lastSaved = edits;
        }

        private void finish() throws IOException {
            save();
            Files.writeString(out.resolve(name + ".steps"), String.join("\n", lines) + "\n");
        }
    }

    private static void add(Recorder r, PartShapeFactory.Shape shape, String id, float x, float y, float z) {
        try {
            r.line("add " + shape.name().toLowerCase(Locale.ROOT) + " " + id + " " + id + " "
                    + bits(x) + " " + bits(y) + " " + bits(z) + " " + bits(0) + " " + bits(0) + " " + bits(0));
        } catch (IOException e) {
            throw new AssertionError(e);
        }
    }

    private static void transform(Recorder r, int part, float... v) {
        try {
            assertEquals(12, v.length);
            StringBuilder line = new StringBuilder("transform ").append(part);
            for (float f : v) line.append(' ').append(bits(f));
            r.line(line.toString());
        } catch (IOException e) {
            throw new AssertionError(e);
        }
    }

    private static void model(Recorder r, float... v) {
        try {
            assertEquals(9, v.length);
            StringBuilder line = new StringBuilder("model");
            for (float f : v) line.append(' ').append(bits(f));
            r.line(line.toString());
        } catch (IOException e) {
            throw new AssertionError(e);
        }
    }

    private static void parent(Recorder r, int child, int parent) {
        line(r, "parent " + child + " " + parent);
    }

    private static void show(Recorder r, int part, boolean visible) {
        line(r, "show " + part + " " + (visible ? 1 : 0));
    }

    private static void lock(Recorder r, int part, boolean locked) {
        line(r, "lock " + part + " " + (locked ? 1 : 0));
    }

    private static int duplicate(Recorder r, int source) {
        try {
            String actual = r.line("duplicate " + source + " *");
            return placeOf(r.session, actual.split(" ")[2]);
        } catch (IOException e) {
            throw new AssertionError(e);
        }
    }

    private static void merge(Recorder r, List<Integer> parts, String name) {
        try {
            r.line("merge " + join(parts) + " * " + name);
        } catch (IOException e) {
            throw new AssertionError(e);
        }
    }

    private static void remove(Recorder r, int part) {
        line(r, "remove " + part);
    }

    private static void rename(Recorder r, int part, String name) {
        line(r, "rename " + part + " " + name);
    }

    private static void extrude(Recorder r, int face, float amount) {
        line(r, "extrude " + face + " " + bits(amount));
    }

    private static void inset(Recorder r, int face, float amount) {
        line(r, "inset " + face + " " + bits(amount));
    }

    private static void subdivide(Recorder r, int face) {
        int[] loop = loop(r.session, face);
        line(r, "subdivide " + loop[0] + " " + loop[1] + " " + bits(0.25f));
    }

    private static void split(Recorder r, int face) {
        int[] loop = loop(r.session, face);
        line(r, "split " + loop[0] + " " + loop[2]);
    }

    private static void deleteAndCreate(Recorder r, int part, int material) {
        int face = firstQuad(r.session, part);
        int[] loop = loop(r.session, face);
        line(r, "delete " + face);
        line(r, "create " + join(loop) + " " + material);
    }

    private static void mergeVertices(Recorder r, int face) {
        int[] loop = loop(r.session, face);
        line(r, "mergev " + loop[0] + " " + loop[1]);
    }

    private static void scale(Recorder r, int face, float factor) {
        line(r, "scale " + face + " " + bits(factor));
    }

    private static void drag(Recorder r, int part) {
        int face = firstQuad(r.session, part);
        int vertex = loop(r.session, face)[0];
        float[] unique = r.session.model().getAllUniqueVertexPositions();
        assertNotNull(unique);
        float x = unique[vertex * 3] + 0.125f;
        float y = unique[vertex * 3 + 1] - 0.25f;
        float z = unique[vertex * 3 + 2] + 0.375f;
        int[] corners = r.session.model().getMeshIndicesForUniqueVertex(vertex);
        assertTrue(corners.length > 0);
        float[] moved = new float[corners.length * 3];
        for (int i = 0; i < corners.length; i++) {
            moved[i * 3] = x;
            moved[i * 3 + 1] = y;
            moved[i * 3 + 2] = z;
        }
        line(r, "drag " + vertex + " " + bits(x) + " " + bits(y) + " " + bits(z) + " "
                + join(corners) + " " + joinBits(moved));
    }

    private static void material(Recorder r, int id, String name, String layer, boolean emissive,
                                 String tint, float r0, float g, float b, float a) {
        line(r, "material " + id + " " + name + " " + layer + " " + (emissive ? 1 : 0) + " " + tint + " "
                + bits(r0) + " " + bits(g) + " " + bits(b) + " " + bits(a));
    }

    private static void map(Recorder r, int face, int material, float u0, float v0, float u1, float v1,
                            int rotation, boolean autoResize) {
        line(r, "map " + face + " " + material + " " + bits(u0) + " " + bits(v0) + " " + bits(u1) + " "
                + bits(v1) + " " + rotation + " " + (autoResize ? 1 : 0));
    }

    private static void unmap(Recorder r, int face) {
        line(r, "unmap " + face);
    }

    private static void whole(Recorder r, List<Integer> faces, int material) {
        line(r, "whole " + join(faces) + " " + material);
    }

    private static void shade(Recorder r, int part, int first, int count, boolean smooth) {
        List<Integer> faces = faceIds(r.session, part).subList(first, first + count);
        line(r, "shade " + join(faces) + " " + (smooth ? 1 : 0));
    }

    private static void autoSmooth(Recorder r, int part, int face, float degrees) {
        line(r, "auto " + part + " " + face + " " + bits(degrees));
    }

    private static void sharp(Recorder r, int part) {
        int face = firstQuad(r.session, part);
        int[] loop = loop(r.session, face);
        float[] positions = r.session.model().getAllUniqueVertexPositions();
        assertNotNull(positions);
        int a = loop[0] * 3, b = loop[1] * 3;
        float[] edge = {positions[a], positions[a + 1], positions[a + 2],
                positions[b], positions[b + 1], positions[b + 2]};
        line(r, "sharp " + part + " " + joinBits(edge).replace(",", " ") + " 1");
    }

    private static void clearSharp(Recorder r, int part) {
        line(r, "clearsharp " + part);
    }

    private static void line(Recorder r, String text) {
        try {
            r.line(text);
        } catch (IOException e) {
            throw new AssertionError(e);
        }
    }

    // ------------------------------------------------------------------------------------------------
    // One step in both directions. The wildcard id is only used while recording; the recorded line
    // contains the id Java chose, and replay gives that same id to the native operation.

    private static String applyLine(HeadlessOmo.Session session, String line, boolean recording) {
        String[] t = line.split(" ");
        EditableModelAccess access = new EditableModelAccess(session);
        switch (t[0]) {
            case "add" -> {
                PartShapeFactory.Shape shape = PartShapeFactory.Shape.valueOf(t[1].toUpperCase(Locale.ROOT));
                access.parts().addPartFromGeometry(t[2], t[3], PartShapeFactory.createGeometry(shape, t[3],
                        new Vector3f(floatBit(t[4]), floatBit(t[5]), floatBit(t[6]))),
                        new Vector3f(floatBit(t[7]), floatBit(t[8]), floatBit(t[9])));
            }
            case "transform" -> {
                float[] v = new float[12];
                for (int i = 0; i < v.length; i++) v[i] = floatBit(t[i + 2]);
                ModelPartDescriptor part = access.part(Integer.parseInt(t[1]));
                access.parts().setPartTransform(part.id(), new PartTransform(vector(v, 0), vector(v, 3),
                        vector(v, 6), vector(v, 9)));
            }
            case "parent" -> {
                ModelPartDescriptor child = access.part(Integer.parseInt(t[1]));
                String parent = t[2].equals("-") ? null : access.part(Integer.parseInt(t[2])).id();
                assertTrue(access.parts().setPartParent(child.id(), parent));
            }
            case "show" -> {
                ModelPartDescriptor part = access.part(Integer.parseInt(t[1]));
                boolean visible = Integer.parseInt(t[2]) != 0;
                access.parts().setPartVisible(part.id(), visible);
                assertEquals(visible, access.part(Integer.parseInt(t[1])).visible());
            }
            case "lock" -> {
                ModelPartDescriptor part = access.part(Integer.parseInt(t[1]));
                boolean locked = Integer.parseInt(t[2]) != 0;
                access.parts().setPartLocked(part.id(), locked);
                assertEquals(locked, access.part(Integer.parseInt(t[1])).locked());
            }
            case "duplicate" -> {
                int source = Integer.parseInt(t[1]);
                if (recording && t[2].equals("*")) {
                    ModelPartDescriptor added = access.parts().duplicatePart(access.part(source).id()).orElseThrow();
                    return "duplicate " + source + " " + added.id();
                }
                assertTrue(!t[2].equals("*"));
                int added = access.nativeModel().duplicatePart(source, t[2]);
                assertTrue(added >= 0);
                return line;
            }
            case "merge" -> {
                int[] places = ints(t[1]);
                if (recording && t[2].equals("*")) {
                    List<String> ids = new ArrayList<>();
                    for (int place : places) ids.add(access.part(place).id());
                    ModelPartDescriptor merged = access.parts().mergeParts(ids, t[3]).orElseThrow();
                    return "merge " + t[1] + " " + merged.id() + " " + t[3];
                }
                assertTrue(!t[2].equals("*"));
                assertTrue(access.nativeModel().mergeParts(places, t[2], t[3]) >= 0);
                return line;
            }
            case "remove" -> assertTrue(access.parts().removePart(access.part(Integer.parseInt(t[1])).id()));
            case "rename" -> assertTrue(access.parts().renamePart(access.part(Integer.parseInt(t[1])).id(), t[2]).isPresent());
            case "model" -> {
                TransformState transform = session.transform();
                transform.setPosition(floatBit(t[1]), floatBit(t[2]), floatBit(t[3]));
                transform.setRotation(floatBit(t[4]), floatBit(t[5]), floatBit(t[6]));
                transform.setScale(floatBit(t[7]), floatBit(t[8]), floatBit(t[9]));
            }
            case "extrude" -> assertNotNull(session.model().extrudeFaces(
                    new int[]{Integer.parseInt(t[1])}, floatBit(t[2])));
            case "inset" -> assertNotNull(session.model().insetFaces(
                    new int[]{Integer.parseInt(t[1])}, floatBit(t[2])));
            case "subdivide" -> assertTrue(session.model().subdivideEdgeAtParameter(
                    Integer.parseInt(t[1]), Integer.parseInt(t[2]), floatBit(t[3])) >= 0);
            case "split" -> assertTrue(session.model().insertEdgeBetweenVertices(
                    Integer.parseInt(t[1]), Integer.parseInt(t[2])));
            case "delete" -> assertTrue(session.model().deleteFace(Integer.parseInt(t[1])));
            case "create" -> assertTrue(session.model().createFaceFromVertices(ints(t[1]), Integer.parseInt(t[2])));
            case "mergev" -> assertTrue(session.model().mergeVertices(Integer.parseInt(t[1]), ints(t[2])));
            case "scale" -> assertTrue(session.model().scaleFaces(new int[]{Integer.parseInt(t[1])},
                    floatBit(t[2]), null));
            case "drag" -> {
                int[] corners = ints(t[5]);
                float[] positions = floats(t[6]);
                assertEquals(corners.length * 3, positions.length);
                session.model().moveVertices(new int[]{Integer.parseInt(t[1])},
                        new float[]{floatBit(t[2]), floatBit(t[3]), floatBit(t[4])});
                session.model().commitVertexPositions();
                session.model().getPartManager().syncPartVerticesFromWorldPos(corners, positions);
            }
            case "material" -> access.textures().registerMaterial(new MaterialDefinition(
                    Integer.parseInt(t[1]), t[2], 0, MaterialDefinition.RenderLayer.valueOf(t[3]),
                    new MaterialDefinition.MaterialProperties(Integer.parseInt(t[4]) != 0,
                            (int) Long.parseLong(t[5], 16),
                            new float[]{floatBit(t[6]), floatBit(t[7]), floatBit(t[8]), floatBit(t[9])})));
            case "map" -> {
                access.textures().setFaceMapping(new FaceTextureMapping(Integer.parseInt(t[1]), Integer.parseInt(t[2]),
                        new FaceTextureMapping.UVRegion(floatBit(t[3]), floatBit(t[4]), floatBit(t[5]), floatBit(t[6])),
                        FaceTextureMapping.UVRotation.fromDegrees(Integer.parseInt(t[7])), Integer.parseInt(t[8]) != 0));
                session.model().refreshUVs();
            }
            case "unmap" -> {
                access.textures().removeFaceMapping(Integer.parseInt(t[1]));
                session.model().refreshUVs();
            }
            case "whole" -> {
                int[] faces = ints(t[1]);
                int[] materials = new int[faces.length];
                Arrays.fill(materials, Integer.parseInt(t[2]));
                session.model().setFaceMaterials(faces, materials);
            }
            case "shade" -> session.model().getShading().setSmooth(ints(t[1]), Integer.parseInt(t[2]) != 0);
            case "auto" -> session.model().getShading().setAutoSmooth(
                    List.of(access.part(Integer.parseInt(t[1])).id()), ints(t[2]), floatBit(t[3]));
            case "sharp" -> {
                float[] edges = new float[6];
                for (int i = 0; i < edges.length; i++) edges[i] = floatBit(t[i + 2]);
                session.model().getShading().markSharp(List.of(access.part(Integer.parseInt(t[1])).id()), edges,
                        Integer.parseInt(t[8]) != 0);
            }
            case "clearsharp" -> session.model().getShading().clearAllSharp(
                    List.of(access.part(Integer.parseInt(t[1])).id()));
            default -> throw new AssertionError("unknown step: " + line);
        }
        return line;
    }

    /** Small helpers keep the step switch readable without exposing the native document to the format code. */
    private static final class EditableModelAccess {
        private final HeadlessOmo.Session session;

        private EditableModelAccess(HeadlessOmo.Session session) {
            this.session = session;
        }

        private ModelPartManager parts() {
            return session.model().getPartManager();
        }

        private com.openmason.engine.modeling.uv.FaceTextureManager textures() {
            return session.model().getFaceTextureManager();
        }

        private NativeModel nativeModel() {
            return textures().nativeModel();
        }

        private ModelPartDescriptor part(int place) {
            return MeshStepsFixtureTest.part(session, place);
        }
    }

    private static ModelPartDescriptor part(HeadlessOmo.Session session, int place) {
        List<ModelPartDescriptor> parts = session.model().getPartManager().getAllParts();
        assertTrue(place >= 0 && place < parts.size(), "part place " + place);
        return parts.get(place);
    }

    private static int placeOf(HeadlessOmo.Session session, String id) {
        List<ModelPartDescriptor> parts = session.model().getPartManager().getAllParts();
        for (int i = 0; i < parts.size(); i++) if (parts.get(i).id().equals(id)) return i;
        throw new AssertionError("no part " + id);
    }

    private static List<Integer> faceIds(HeadlessOmo.Session session, int part) {
        MeshRange range = part(session, part).meshRange();
        assertNotNull(range, "part has no mesh range");
        List<Integer> out = new ArrayList<>();
        for (int face = range.faceStart(); face < range.faceStart() + range.faceCount(); face++) {
            if (session.model().getTopology().getFace(face) != null) out.add(face);
        }
        assertTrue(!out.isEmpty(), "part has no faces");
        return out;
    }

    private static int firstFace(HeadlessOmo.Session session, int part) {
        return faceIds(session, part).getFirst();
    }

    private static int firstQuad(HeadlessOmo.Session session, int part) {
        for (int face : faceIds(session, part)) if (loop(session, face).length == 4) return face;
        throw new AssertionError("part has no quad");
    }

    private static int[] loop(HeadlessOmo.Session session, int face) {
        var topology = session.model().getTopology();
        assertNotNull(topology);
        var value = topology.getFace(face);
        assertNotNull(value, "face " + face);
        return value.vertexIndices().clone();
    }

    private static Vector3f vector(float[] v, int at) {
        return new Vector3f(v[at], v[at + 1], v[at + 2]);
    }

    private static int[] ints(String text) {
        if (text.isEmpty()) return new int[0];
        String[] values = text.split(",");
        int[] out = new int[values.length];
        for (int i = 0; i < values.length; i++) out[i] = Integer.parseInt(values[i]);
        return out;
    }

    private static float[] floats(String text) {
        if (text.isEmpty()) return new float[0];
        String[] values = text.split(",");
        float[] out = new float[values.length];
        for (int i = 0; i < values.length; i++) out[i] = floatBit(values[i]);
        return out;
    }

    private static float floatBit(String text) {
        return Float.intBitsToFloat((int) Long.parseLong(text, 16));
    }

    private static String bits(float value) {
        return String.format(Locale.ROOT, "%08x", Float.floatToRawIntBits(value) & 0xffffffffL);
    }

    private static String join(int[] values) {
        return Arrays.stream(values).mapToObj(Integer::toString).reduce((a, b) -> a + "," + b).orElse("");
    }

    private static String join(List<Integer> values) {
        return values.stream().map(String::valueOf).reduce((a, b) -> a + "," + b).orElse("");
    }

    private static String joinBits(float[] values) {
        StringBuilder out = new StringBuilder();
        for (float value : values) {
            if (!out.isEmpty()) out.append(',');
            out.append(bits(value));
        }
        return out.toString();
    }
}
