package com.openmason.main.systems.rendering.model.io.omo;

import com.fasterxml.jackson.databind.JsonNode;
import com.fasterxml.jackson.databind.ObjectMapper;
import com.openmason.engine.format.omo.CendaShadingStore;
import com.openmason.engine.format.omo.OMOFormat;
import com.openmason.engine.modeling.core.NativeModel;
import com.openmason.engine.modeling.extraction.FaceExtractor;
import com.openmason.engine.modeling.parts.ModelPartDescriptor;
import com.openmason.engine.modeling.parts.ModelPartManager;
import com.openmason.engine.modeling.parts.PartMeshRebuilder;
import com.openmason.engine.modeling.parts.PartShapeFactory;
import com.openmason.engine.modeling.parts.PartTransform;
import com.openmason.engine.modeling.uv.FaceProjectionUtil;
import com.openmason.engine.rig.CendaRig;
import com.openmason.engine.rig.Skin;
import com.openmason.main.systems.skeleton.AttachmentStore;
import com.openmason.main.systems.skeleton.SkinAuthoring;
import com.openmason.main.systems.skeleton.SkinMirrorMap;
import com.openmason.main.systems.skeleton.SkinPosePalette;
import com.openmason.main.systems.skeleton.vertexdata.VertexDataAuthoring;
import org.joml.Matrix4f;
import org.joml.Vector3f;
import org.junit.jupiter.api.BeforeAll;
import org.junit.jupiter.api.Tag;
import org.junit.jupiter.api.Test;
import org.junit.jupiter.api.io.TempDir;

import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.Collection;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Set;
import java.util.TreeSet;

import static com.openmason.main.systems.rendering.model.io.omo.MeshStepsFixtureTest.bits;
import static com.openmason.main.systems.rendering.model.io.omo.MeshStepsFixtureTest.faceIds;
import static com.openmason.main.systems.rendering.model.io.omo.MeshStepsFixtureTest.firstQuad;
import static com.openmason.main.systems.rendering.model.io.omo.MeshStepsFixtureTest.floatBit;
import static com.openmason.main.systems.rendering.model.io.omo.MeshStepsFixtureTest.ints;
import static com.openmason.main.systems.rendering.model.io.omo.MeshStepsFixtureTest.join;
import static com.openmason.main.systems.rendering.model.io.omo.MeshStepsFixtureTest.joinBits;
import static com.openmason.main.systems.rendering.model.io.omo.MeshStepsFixtureTest.loop;
import static com.openmason.main.systems.rendering.model.io.omo.MeshStepsFixtureTest.manifest;
import static com.openmason.main.systems.rendering.model.io.omo.MeshStepsFixtureTest.part;
import static com.openmason.main.systems.rendering.model.io.omo.MeshStepsFixtureTest.placeOf;
import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertNotNull;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/**
 * The rigging pane's edits as files for the C++ Rigging workspace: bones, sockets, skin weights, shape keys and vertex
 * groups, alone and between mesh edits. Record with {@code -Dopenmason.rigging.record=true}; otherwise replay the
 * recorded steps and compare manifests. Mesh steps are {@link MeshStepsFixtureTest}'s lines.
 */
@Tag("regression")
class RigStepsFixtureTest {

    private static final Path FILES = Path.of("../openmason-engine/cenda/tests/fixtures/editor/rigging");
    private static final int SAVE_EVERY = 6;

    /** Each recording and the sections its files must really hold. */
    private static final Map<String, List<String>> CASES = new LinkedHashMap<>();

    static {
        CASES.put("bones", List.of("bones"));
        CASES.put("sockets", List.of("bones", "attachmentPoints"));
        CASES.put("skin", List.of("bones", "skin"));
        CASES.put("keys", List.of("bones", "morphs"));
        CASES.put("groups", List.of("bones", "vertexGroups"));
        CASES.put("topology", List.of("bones", "skin", "morphs", "vertexGroups", "attachmentPoints"));
        CASES.put("reopen", List.of("bones", "skin", "morphs", "vertexGroups", "attachmentPoints"));
    }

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
        if (Boolean.getBoolean("openmason.rigging.record")) {
            recordStart();
            for (String name : CASES.keySet()) recordCase(name);
        } else {
            for (String name : CASES.keySet()) replayCase(name);
        }
        for (Map.Entry<String, List<String>> e : CASES.entrySet()) holds(e.getKey(), e.getValue());
    }

    @Test
    void mirroredNames() throws Exception {
        StringBuilder out = new StringBuilder();
        for (String name : NAMES) {
            String mirrored = SkinMirrorMap.mirrorName(name);
            out.append(name).append('\t').append(mirrored == null ? "-" : mirrored).append('\n');
        }
        Path file = FILES.resolve("mirror_names.txt");
        if (Boolean.getBoolean("openmason.rigging.record")) {
            Files.createDirectories(FILES);
            Files.writeString(file, out);
        }
        assertEquals(Files.readString(file), out.toString());
    }

    private static final String[] NAMES = {
        "arm_left", "arm_right", "ArmLeft", "ArmRight", "armLeft", "armRight", "LEFT_EYE", "RIGHT_EYE", "LeftLeg", "RightLeg",
        "left", "right", "Left", "RIGHT", "lEFT", "rIgHt", "leg.left", "leg-right", "left hand", "hand left 01", "left_right",
        "upright", "Upright", "leftover", "Leftover", "leftOver", "bright", "Bright", "brightLeft", "copyright_l", "uprightRight",
        "LEFTARM", "ARMLEFT", "armLEFT", "left2", "2left", "leftleft", "bright_left",
        "arm_l", "arm_r", "Arm.L", "Arm.R", "l_hand", "R_hand", "hand_R_01", "hand-l-2", "hand l", "r foot", "a.l.r", "l", "R",
        "_l", "l.", "arm__r", "arml", "armr", "arm_l2", "arm_lr",
        "ArmL", "ArmR", "LArm", "RArm", "Lamp", "Rib", "LARM", "RAMP", "LaRm", "arm1L", "ARML", "L1", "LLeg", "RL", "ArmLR",
        "Spine", "head", "Tail_01", "Roll", "-", " l ", "Bl_r", "Élan_l", "ÉcoleL"
    };

    // ------------------------------------------------------------------------------------------------
    // The model all recordings start from.

    private void recordStart() throws IOException {
        Files.createDirectories(FILES);
        Path texture = tmp.resolve("texture.omt");
        Files.write(texture, new byte[]{1, 2, 3, 4});
        HeadlessOmo.Session s = HeadlessOmo.create("RigSteps", texture);
        startPart(s, PartShapeFactory.Shape.CYLINDER, "body", "Body", 0.6f, 1.2f, 0.6f, 0, 0.6f, 0, 0);
        startPart(s, PartShapeFactory.Shape.SPHERE, "head", "Head", 0.5f, 0.5f, 0.5f, 0, 1.6f, 0, 0);
        startPart(s, PartShapeFactory.Shape.CUBE, "arm-l", "Arm_L", 0.2f, 0.8f, 0.2f, -0.6f, 0.8f, 0, -15);
        startPart(s, PartShapeFactory.Shape.CUBE, "arm-r", "Arm_R", 0.2f, 0.8f, 0.2f, 0.6f, 0.8f, 0, 15);
        startPart(s, PartShapeFactory.Shape.CUBE, "leg-l", "leg.left", 0.2f, 0.6f, 0.2f, -0.1f, -0.3f, 0, 0);
        startPart(s, PartShapeFactory.Shape.CUBE, "leg-r", "leg.right", 0.2f, 0.6f, 0.2f, 0.1f, -0.3f, 0, 0);
        startPart(s, PartShapeFactory.Shape.CONE, "hat", "Hat", 0.4f, 0.3f, 0.4f, 0, 0.35f, 0, 0);
        s.bones().put(bone("b-spine", "Spine", null, 0, 0.1f, 0, 0, 1, 0));
        s.bones().put(bone("b-head", "Head", "b-spine", 0, 0, 0, 0, 0.5f, 0));
        s.bones().put(bone("b-arm-l", "Arm.L", "b-spine", -0.5f, 0, 0, -0.1f, -0.7f, 0));
        s.bones().put(bone("b-arm-r", "Arm.R", "b-spine", 0.5f, 0, 0, 0.1f, -0.7f, 0));
        s.bones().put(bone("b-leg-l", "LegLeft", "body", -0.1f, -0.6f, 0, 0, -0.6f, 0));
        s.bones().put(bone("b-leg-r", "LegRight", "body", 0.1f, -0.6f, 0, 0, -0.6f, 0));
        assertTrue(s.model().getPartManager().setPartParent("hat", "b-head"));
        HeadlessOmo.save(s, FILES.resolve("start.omo"));
    }

    private static void startPart(HeadlessOmo.Session s, PartShapeFactory.Shape shape, String id, String name,
                                  float w, float h, float d, float x, float y, float z, float rz) {
        ModelPartManager parts = s.model().getPartManager();
        parts.addPartFromGeometry(id, name, PartShapeFactory.createGeometry(shape, name, new Vector3f(w, h, d)), new Vector3f());
        parts.setPartTransform(id, new PartTransform(new Vector3f(), new Vector3f(x, y, z), new Vector3f(0, 0, rz),
                new Vector3f(1, 1, 1)));
    }

    private static OMOFormat.BoneEntry bone(String id, String name, String parent, float x, float y, float z,
                                            float ex, float ey, float ez) {
        return new OMOFormat.BoneEntry(id, name, parent, 0, 0, 0, x, y, z, 0, 0, 0, ex, ey, ez);
    }

    // ------------------------------------------------------------------------------------------------
    // Recording, replay.

    private void recordCase(String name) throws IOException {
        Recorder r = new Recorder(name);
        switch (name) {
            case "bones" -> bones(r);
            case "sockets" -> sockets(r);
            case "skin" -> skin(r);
            case "keys" -> keys(r);
            case "groups" -> groups(r);
            case "topology" -> topology(r);
            case "reopen" -> reopen(r);
            default -> throw new AssertionError(name);
        }
        r.save();
        Files.writeString(FILES.resolve(name + ".steps"), String.join("\n", r.lines) + "\n");
    }

    private void replayCase(String name) throws IOException {
        Editor editor = null;
        int saves = 0;
        for (String line : Files.readAllLines(FILES.resolve(name + ".steps"))) {
            if (line.isBlank()) continue;
            String[] at = line.split(" ");
            if (at[0].equals("open")) {
                editor = new Editor(FILES.resolve(at[1]));
            } else if (at[0].equals("save")) {
                assertNotNull(editor);
                Path actual = tmp.resolve(at[1]);
                editor.save(actual);
                assertEquals(manifest(FILES.resolve(at[1])), manifest(actual), name + " " + line);
                saves++;
            } else {
                assertNotNull(editor);
                assertEquals(line, editor.step(line.split(" = ")[0]), name);
            }
        }
        assertTrue(saves > 0, name + " has no save");
    }

    /** The recorded files hold the sections the recording is about: an empty one proves nothing. */
    private static void holds(String name, List<String> sections) throws IOException {
        Set<String> found = new HashSet<>();
        for (String line : Files.readAllLines(FILES.resolve(name + ".steps"))) {
            if (!line.startsWith("save ")) continue;
            JsonNode root = new ObjectMapper().readTree(manifest(FILES.resolve(line.substring(5))));
            for (String section : sections) {
                JsonNode node = root.get(section);
                if (node == null || node.isEmpty()) continue;
                boolean rows = switch (section) {
                    case "skin" -> !node.path("parts").isEmpty();
                    case "morphs", "vertexGroups" -> node.findValues("parts").stream().anyMatch(p -> !p.isEmpty());
                    default -> true;
                };
                if (rows) found.add(section);
            }
        }
        assertEquals(Set.copyOf(sections), found, name);
    }

    private static final class Recorder {
        private final String name;
        private final List<String> lines = new ArrayList<>();
        private Editor e;
        private int edits;
        private int lastSaved;

        private Recorder(String name) throws IOException {
            this.name = name;
            open("start.omo");
        }

        private void open(String file) throws IOException {
            lines.add("open " + file);
            e = new Editor(FILES.resolve(file));
        }

        /** Does a step and writes it down. */
        private void step(String text) {
            lines.add(e.step(text));
            edits++;
            if (edits % SAVE_EVERY == 0) save();
        }

        private void refused(String text) {
            step(text);
            String written = lines.getLast().startsWith("save ") ? lines.get(lines.size() - 2) : lines.getLast();
            assertTrue(written.endsWith(" = refused"), written);
        }

        private void done(String text) {
            step(text);
            String written = lines.getLast().startsWith("save ") ? lines.get(lines.size() - 2) : lines.getLast();
            assertTrue(!written.endsWith(" = refused") && !written.endsWith(" = 0"), written);
        }

        private String save() {
            String file = name + "-" + edits + ".omo";
            if (lastSaved != edits) {
                try {
                    e.save(FILES.resolve(file));
                } catch (IOException x) {
                    throw new AssertionError(x);
                }
                lines.add("save " + file);
                lastSaved = edits;
            }
            return file;
        }
    }

    // ------------------------------------------------------------------------------------------------
    // The recordings.

    private static void bones(Recorder r) {
        r.done("bone-add b-tail Tail part:0");
        r.step("bone-set b-tail " + f(0, 0.1f, 0, 0, -0.4f, -0.3f, -30, 10, 0, 0, 0.05f, -0.5f));
        r.done("bone-add b-tip * bone:b-tail");
        r.step("bone-rename b-tip TailTip");
        r.step("bone-set b-tip " + f(0.05f, 0, 0, 0.1f, 0.2f, 0, 0, 45, 20, 0, 0.3f, -0.1f));
        r.done("bone-add b-loose Loose -");

        r.done("bone-parent b-loose bone:b-tip");
        r.refused("bone-parent b-tail bone:b-loose");
        r.refused("bone-parent b-tail bone:b-tail");
        r.done("bone-parent b-loose part:2");
        r.done("bone-parent b-loose -");
        r.step("bone-set b-loose " + f(0.1f, -0.2f, 0.3f, -1, 0.5f, 0.25f, 20, -35, 50, 0.2f, 0.7f, -0.1f));

        r.step("add cube flag Flag " + f(0.3f, 0.2f, 0.1f, 0.05f, 0.1f, 0));
        r.step("transform 7 " + f(0.05f, 0.1f, 0, -0.4f, 0.3f, 0.6f, 15, 25, -40, 1.2f, 0.8f, 1.1f));
        r.step("parent 7 2");
        r.done("bone-bind b-loose 7");
        r.step("transform 7 " + f(0.05f, 0.1f, 0, 0, 0.1f, 0, 0, 25, -40, 1.2f, 0.8f, 1.1f));
        r.step("bone-set b-loose " + f(0.1f, -0.2f, 0.3f, -1, 0.5f, 0.25f, 20, 35, -10, 0.2f, 0.7f, -0.1f));

        r.done("bone-bind b-arm-r 3");
        r.step("bone-set b-arm-r " + f(0, 0, 0, 0.5f, 0, 0, 0, 0, 35, 0.1f, -0.7f, 0));
        r.step("transform 3 " + f(0, 0.4f, 0, 0.1f, 0, 0.05f, 0, 10, 15, 1, 1, 1));
        r.refused("bone-bind b-arm-r 3"); // hangs there already: the bone still stretches to it
        r.done("bone-bind b-tip 6");
        r.step("parent 7 -");

        r.done("bone-parent b-head -");
        r.step("transform 0 " + f(0, 0, 0, 0.2f, 0.7f, -0.1f, 0, 30, 5, 1, 1.1f, 1));
        r.done("bone-bind b-leg-l 4");
        r.step("transform 0 " + f(0, 0.2f, 0, 0.2f, 0.7f, -0.1f, 10, 50, 5, 1, 1.1f, 1.2f));
        r.step("parent 5 4");
        r.done("bone-bind b-leg-r 5"); // from under a part to under a bone

        r.step("parent 7 5");
        r.done("bone-delete b-spine"); // both arm bones hang from it
        r.done("bone-delete b-arm-r"); // a part hangs from it
        r.step("remove 0"); // bones hang from it
        r.step("remove " + placeOf(r.e.session, "leg-r")); // hangs from a bone, a part hangs from it
        r.done("bone-parent b-leg-r part:" + placeOf(r.e.session, "head"));

        r.done("bone-parent b-tail -");
        r.done("bone-delete b-tail");
        r.step("parent " + placeOf(r.e.session, "arm-r") + " " + placeOf(r.e.session, "head"));
        r.done("bone-bind b-arm-l " + placeOf(r.e.session, "arm-l"));
        r.done("bone-add b-last * bone:b-arm-l");
        r.refused("bone-delete b-spine");
    }

    private static void sockets(Recorder r) {
        r.step("socket-add s-root -");
        r.step("socket-add s-arm 2");
        r.step("socket-add s-hat 6");
        r.step("transform 2 " + f(0.05f, 0.4f, 0, -0.7f, 0.9f, 0.1f, 10, 20, -30, 1, 1.2f, 1));
        r.step("socket-add s-arm2 2");
        r.step("socket-set s-root " + f(0.1f, 2, -0.3f, 10, 20, 30, 1, 1, 1));

        r.step("socket-rename s-arm Hand");
        r.step("socket-set s-arm " + f(-0.8f, 0.4f, 0.15f, 0, 90, -45, 0.5f, 1.5f, 2));
        r.step("socket-parent s-root 0");
        r.step("socket-parent s-hat 6"); // the parent it has: nothing changes but its place in the list
        for (int k = 0; k < 6; k++) r.step("socket-face s-face" + k + " " + faceIds(r.e.session, 2).get(k));
        r.step("socket-face s-straight " + faceIds(r.e.session, 4).get(0));
        r.step("socket-face s-again " + faceIds(r.e.session, 2).get(1));
        r.step("socket-rename s-again SOCKET_FACE_" + faceIds(r.e.session, 2).get(2) + "_2");
        r.step("socket-face s-third " + faceIds(r.e.session, 2).get(2));
        r.step("socket-face s-ball " + faceIds(r.e.session, 1).get(37));
        r.step("socket-face s-cone " + faceIds(r.e.session, 6).get(3));
        r.step("socket-face s-round " + faceIds(r.e.session, 0).getLast());

        r.step(r.e.drag(r.e.uniqueOf(3, 0), 0.1f, -0.05f, 0.15f)); // a face that is not flat
        for (int k = 0; k < 6; k += 2) r.step("socket-face s-bent" + k + " " + faceIds(r.e.session, 3).get(k));
        r.step("rename 2 Renamed"); // the sockets keep the old name
        r.step("socket-set s-arm2 " + f(-0.8f, 0.4f, 0.15f, 0, 0, 0, 1, 1, 1));
        r.step("remove 2"); // and the part's id
        r.step("socket-parent s-arm -");
        r.done("socket-delete s-face3");
        r.step("socket-parent s-face0 " + placeOf(r.e.session, "head"));
        r.refused("socket-delete s-face3");
        r.step("show 0 0");
        r.step("socket-add s-hidden 0");
        r.done("socket-delete s-root");
        r.step("socket-add s-last -"); // named by how many there are: a name can come twice
    }

    private static void skin(Recorder r) {
        String all = "b-spine,b-head,b-arm-l,b-arm-r,b-leg-l,b-leg-r";
        r.done("skin-auto 0 " + all + " " + f(2, 0.05f) + " 0");
        r.done("skin-auto 1,2 b-head,b-arm-l " + f(1.5f, 0) + " 0");
        r.done("skin-auto 4,5 " + all + " " + f(0, 0.05f) + " 0"); // rigid
        r.done("skin-auto 6 b-spine,b-head " + f(3, 0.05f) + " 1");
        r.done("skin-auto 0 " + all + " " + f(4, 0.02f) + " 4");
        r.done("skin-auto 3 " + all + " " + f(1, 0.3f) + " 2");

        r.done("skin-prune 0,1 " + f(0.2f));
        r.done("skin-normalize 0,1,2,3,4,5,6");
        r.done("skin-clear 1,3");
        r.done("skin-mirror 2,3 0 -1 " + f(0.01f)); // left arm to right arm
        r.done("skin-paint " + at(r, 0, 5) + " " + f(0.35f) + " bone:b-arm-r add " + f(0.5f));
        r.done("skin-mirror 0 0 1 " + f(0.01f)); // within the body

        r.done("skin-paint " + at(r, 1, 30) + " " + f(0.2f) + " bone:b-head add " + f(0.75f));
        r.done("skin-paint " + at(r, 1, 30) + " " + f(0.15f) + " part:1 replace " + f(0.6f));
        r.done("skin-paint " + at(r, 1, 60) + " " + f(0.3f) + " bone:b-spine replace " + f(0.4f));
        r.done("skin-mirror 1 2 1 " + f(0.02f));
        r.step("skin-mirror 1 2 -1 " + f(0)); // no tolerance: only exact partners
        r.done("skin-paint " + at(r, 0, 12) + " " + f(0.4f) + " part:0 add " + f(0.3f));

        r.done("skin-paint " + at(r, 0, 12) + " " + f(0.5f) + " bone:b-spine subtract " + f(0.35f));
        r.done("skin-paint " + at(r, 0, 20) + " " + f(0.6f) + " bone:b-spine smooth " + f(0.8f));
        r.done("skin-paint " + at(r, 2, 4) + " " + f(0.7f) + " part:2 smooth " + f(1));
        r.done("skin-paint " + f(0, 0.2f, 0) + " " + f(0.9f) + " part:4 add " + f(0.25f)); // over several parts
        r.step("skin-paint " + f(9, 9, 9) + " " + f(0.5f) + " bone:b-leg-r add " + f(1)); // over none
        r.done("skin-paint " + at(r, 5, 0) + " " + f(0.01f) + " bone:b-leg-l replace " + f(1)); // one place

        r.step("show 6 0");
        r.done("skin-paint " + at(r, 6, 0) + " " + f(0.6f) + " bone:b-head replace " + f(0.9f)); // past the hidden hat
        r.done("skin-auto 6 b-head " + f(2, 0.05f) + " 0"); // the hidden part itself
        r.step("show 6 1");
        r.done("skin-paint " + at(r, 6, 0) + " " + f(0.2f) + " part:1 add " + f(0.45f));
        r.done("skin-prune 0,1,2,3,4,5,6 " + f(0.1f));

        r.done("bone-delete b-arm-l"); // it has weights
        r.save(); // as they are: what is left of a vertex does not add up to 1
        r.done("skin-paint " + at(r, 2, 0) + " " + f(0.5f) + " bone:b-spine add " + f(0.2f));
        r.done("skin-normalize 2");
        r.done("skin-mirror 2,3 0 1 " + f(0.05f)); // Arm.R has no partner any more
        r.step("remove 1"); // a joint and a skin at once
        r.done("bone-add b-new NewRight part:0");

        r.done("bone-add b-new2 NewLeft part:0");
        r.step("bone-set b-new " + f(0, 0, 0, 0.3f, 0, 0, 0, 0, -40, 0, 0.4f, 0));
        r.step("bone-set b-new2 " + f(0, 0, 0, -0.3f, 0, 0, 0, 0, 40, 0, 0.4f, 0));
        r.done("skin-auto 0,1 b-new,b-new2,b-spine " + f(2, 0) + " 2");
        r.step("transform 0 " + f(0, 0, 0, 0, 0.5f, 0, 0, 90, 0, 1, 1, 1));
        r.done("skin-mirror 0,1,2,3,4,5 0 1 " + f(0.03f));
        r.step("remove " + placeOf(r.e.session, "leg-l")); // a joint of other parts' weights
        r.save();
        r.done("skin-clear 0,2");
    }

    private static void keys(Recorder r) {
        r.done("key-begin");
        r.step(r.e.drag(r.e.uniqueOf(2, 0), -0.1f, 0.05f, 0.2f));
        r.step(r.e.drag(r.e.uniqueOf(2, 1), 0.05f, 0, 0.1f));
        r.done("key-capture Key");
        r.done("key-begin");
        r.refused("key-capture Key"); // nothing moved; the capture goes on

        r.step(r.e.drag(r.e.uniqueOf(1, 40), 0, 0.2f, 0));
        r.step(r.e.drag(r.e.uniqueOf(6, 0), 0.1f, 0.3f, -0.05f)); // a second part, under a bone
        r.done("key-capture key"); // becomes key.001
        r.step("transform 3 " + f(0.1f, 0.2f, 0, 0.7f, 0.8f, 0.1f, 20, -30, 15, 1.5f, 0.7f, 1.2f));
        r.done("key-begin");
        r.step(r.e.drag(r.e.uniqueOf(3, 2), 0.2f, 0.1f, 0));

        r.done("key-capture Bend");
        r.done("key-rename Key Smile");
        r.refused("key-rename Smile BEND");
        r.refused("key-rename Smile Basis");
        r.done("key-rename Smile morph:Frown");
        r.done("key-rename frown FROWN"); // found by any case

        r.done("key-default FROWN " + f(0.25f));
        r.done("key-range FROWN " + f(0.5f, 1)); // the default follows into the range
        r.done("key-range FROWN " + f(-2, 0.125f));
        r.refused("key-range FROWN " + f(1, 0.5f));
        r.refused("key-range FROWN " + f(-11, 0.5f));
        r.done("key-default Bend " + f(3)); // outside its range: kept

        r.done("key-move Bend 1");
        r.done("key-move Bend 0");
        r.done("key-move FROWN 2");
        r.done("key-begin");
        r.step(r.e.drag(r.e.uniqueOf(4, 6), 0, -0.1f, 0)); // the seam of both legs
        r.step(r.e.drag(r.e.uniqueOf(0, 3), 0.1f, 0, 0.1f));

        r.done("key-replace bend"); // keeps its name, place and range
        r.done("key-begin");
        r.step(r.e.drag(r.e.uniqueOf(1, 50), 0.05f, 0, 0));
        r.done("key-cancel"); // the move stays
        r.done("key-remove key.001");
        r.refused("key-remove key.001");

        r.step("transform 4 " + f(0, 0, 0, -0.1f, -0.3f, 0, 0, 0, 90, 1, 1, 1)); // deltas do not turn with the part
        r.done("key-begin");
        r.step("extrude " + faceIds(r.e.session, 4).get(0) + " " + f(0.2f));
        r.refused("key-capture Late"); // another number of vertices
        r.done("key-cancel");
        r.step("remove 0"); // rows of one part go, the key stays
        r.done("key-begin");
        r.step(r.e.drag(r.e.uniqueOf(3, 4), -0.05f, 0, 0.3f));
        r.done("key-capture Last");
        r.step("show 2 0"); // its rows are not written
        r.step("show 2 1");
    }

    private static void groups(Recorder r) {
        r.done("group-add Empty " + f(1) + " -");
        r.done("group-add Cuff " + f(1) + " " + rows(r, 2, 0, 1, 2, 3));
        r.refused("group-add cuff " + f(1) + " -");
        r.done("group-assign Cuff " + f(0.5f) + " " + rows(r, 2, 0, 4)); // replaces a weight, adds
        r.done("group-assign Cuff " + f(0.75f) + " " + rows(r, 0, 10, 11, 12));
        r.done("group-assign Empty " + f(0.25f) + " " + rows(r, 4, 0, 1, 2, 3, 4, 5, 6, 7)); // some on both legs

        r.done("group-unassign Cuff " + rows(r, 2, 0));
        r.step("group-unassign Cuff " + rows(r, 1, 0)); // not in it
        r.done("group-assign Cuff " + f(0) + " 2:5,3;0:0"); // weight 0 is a row too
        r.done("group-rename Empty Legs");
        r.refused("group-rename Legs CUFF");
        r.done("group-rename Legs legs");

        r.done("group-add Top " + f(0.6f) + " " + rows(r, 1, 0, 20, 40, 60) + ";6:0,1,2");
        r.done("group-move Top 0");
        r.done("group-move Top 1");
        r.done("group-move legs 2");
        r.done("group-unassign Cuff 0:0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,"
                + "31,32,33,34,35,36,37,38,39,40,41,42,43,44,45,46,47,48,49,50,51,52,53,54,55,56,57,58,59,60,61,62,63,64,65,"
                + "66,67,68,69,70,71,72,73"); // the whole part: it leaves the group
        r.done("group-assign Cuff " + f(1) + " 0:3,2,1"); // and comes back last

        r.done("group-assign Cuff " + f(1) + " 3:0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23");
        r.done("group-remove Top");
        r.refused("group-remove Top");
        r.step("subdivide " + edge(r, 3, 0) + " " + f(0.25f));
        r.step("show 3 0"); // its rows are not written
        r.done("group-assign legs " + f(0.9f) + " 3:0,24");
        r.step("show 3 1");
        r.step("remove 4");
        r.done("group-add After " + f(0.125f) + " " + rows(r, 4, 0, 1));
        r.done("group-remove legs");
    }

    private static void topology(Recorder r) {
        String all = "b-spine,b-head,b-arm-l,b-arm-r,b-leg-l,b-leg-r";
        loadUp(r);

        r.step("subdivide " + edge(r, 2, 0) + " " + f(0.25f));
        r.done("skin-paint " + at(r, 2, 24) + " " + f(0.3f) + " bone:b-spine add " + f(0.4f));
        r.done("group-assign Grip " + f(0.3f) + " 2:24,25");
        int[] quad = loop(r.e.session, quadWithout(r, 2, 5));
        r.step("split " + quad[0] + " " + quad[2]);
        r.step("extrude " + firstQuad(r.e.session, 2) + " " + f(0.3f));
        r.done("skin-paint " + at(r, 2, r.e.count(2) - 1) + " " + f(0.25f) + " part:2 replace " + f(0.7f));
        r.step("inset " + faceIds(r.e.session, 3).get(2) + " " + f(0.05f));
        r.done("skin-normalize 2,3");
        r.done("key-begin");
        r.step(r.e.drag(r.e.uniqueOf(3, r.e.count(3) - 1), 0.1f, 0.1f, 0.1f));
        r.done("key-capture Second");
        r.done("group-assign Grip " + f(0.8f) + " " + rows(r, 3, r.e.count(3) - 1, r.e.count(3) - 2));

        int face = firstQuad(r.e.session, 4);
        int[] corners = loop(r.e.session, face);
        r.step("delete " + face);
        r.done("skin-paint " + at(r, 4, 0) + " " + f(0.4f) + " bone:b-leg-l add " + f(0.3f));
        r.step("create " + join(corners) + " 0");
        r.done("group-assign Seam " + f(0.45f) + " " + r.e.rows(corners));
        int[] merged = loop(r.e.session, firstQuad(r.e.session, 5));
        r.step("mergev " + merged[0] + " " + merged[1]);
        r.done("skin-auto 5 " + all + " " + f(2, 0.05f) + " 3");
        r.step("scale " + faceIds(r.e.session, 3).get(0) + " " + f(1.4f));
        r.step(r.e.drag(r.e.uniqueOf(2, 6), -0.15f, 0.2f, 0.1f)); // no bake, then an edit that adds vertices
        r.step("subdivide " + edge(r, 2, 3) + " " + f(0.5f));
        r.done("skin-prune 2,3 " + f(0.15f));

        r.step("duplicate 2 arm-copy"); // comes without weights, rows and memberships
        int copy = placeOf(r.e.session, "arm-copy");
        r.done("skin-auto " + copy + " b-arm-l,b-spine " + f(2, 0.05f) + " 0");
        r.done("group-assign Grip " + f(0.55f) + " " + copy + ":0,1,2,3");
        r.done("bone-bind b-arm-l " + copy);
        r.step("show 2 0");
        r.done("skin-paint " + at(r, 2, 0) + " " + f(0.8f) + " bone:b-arm-l add " + f(0.5f));
        r.done("group-assign Seam " + f(0.35f) + " 2:0,1");
        r.step("extrude " + firstQuad(r.e.session, 3) + " " + f(0.1f)); // beside a hidden part
        r.save(); // with a hidden part: its rows are not written
        r.step("show 2 1");
        r.done("skin-normalize 0,1,2,3,4,5,6," + copy);

        r.step("merge 2," + copy + " arms-l Arms_L"); // a new part: weights, rows and memberships are gone
        int arms = placeOf(r.e.session, "arms-l");
        r.done("skin-auto " + arms + " b-spine,b-arm-r " + f(2, 0.1f) + " 0");
        r.done("group-assign Grip " + f(1) + " " + arms + ":0,5,9");
        r.done("key-begin");
        r.step(r.e.drag(r.e.uniqueOf(arms, 2), 0.2f, 0, 0.1f));
        r.done("key-replace First");
        r.step("remove " + placeOf(r.e.session, "arm-r"));
        r.done("skin-mirror " + placeOf(r.e.session, "leg-l") + "," + placeOf(r.e.session, "leg-r") + " 0 1 " + f(0.02f));
        r.step("add cube box Box " + f(0.3f, 0.3f, 0.3f, 0, 0, 0));
        int box = placeOf(r.e.session, "box");
        r.done("skin-paint " + at(r, box, 0) + " " + f(0.2f) + " part:" + box + " add " + f(0.5f));
        r.done("skin-paint " + at(r, box, 0) + " " + f(0.2f) + " bone:b-head add " + f(0.5f));
        r.step("inset " + firstQuad(r.e.session, box) + " " + f(0.05f));
        r.step("bone-set b-head " + f(0, 0, 0, 0, 0, 0, 0, 0, 15, 0, 0.5f, 0));
    }

    /** A model with something of everything on the cubes. */
    private static void loadUp(Recorder r) {
        r.done("skin-auto 2,3,4,5 b-spine,b-arm-l,b-arm-r,b-leg-l,b-leg-r " + f(2, 0.02f) + " 0");
        r.done("group-add Grip " + f(1) + " " + rows(r, 2, 0, 1, 2) + ";" + rows(r, 3, 0, 1));
        r.done("group-add Seam " + f(0.5f) + " " + rows(r, 4, 0, 1, 2, 3, 4, 5, 6, 7));
        r.done("key-begin");
        r.step(r.e.drag(r.e.uniqueOf(2, 0), 0.1f, 0.2f, 0));
        r.step(r.e.drag(r.e.uniqueOf(3, 6), 0, 0.2f, 0.1f));
        r.step(r.e.drag(r.e.uniqueOf(4, 2), 0, -0.1f, 0.1f));
        r.done("key-capture First");
        r.step("socket-add s-one 2");
    }

    /** Files of the editor's own opened again: the rows are now those of the file's vertices. */
    private static void reopen(Recorder r) throws IOException {
        loadUp(r);
        r.step("extrude " + firstQuad(r.e.session, 3) + " " + f(0.2f));
        String file = r.save();
        r.open(file);
        // Nothing has baked since the weights were loaded: this edit loses the part's.
        r.step("subdivide " + edge(r, 2, 0) + " " + f(0.25f));
        // That one baked, so the others are known by now.
        r.step("extrude " + firstQuad(r.e.session, 4) + " " + f(0.1f));
        r.done("group-assign Grip " + f(0.4f) + " 2:24");
        r.done("skin-paint " + at(r, 2, 0) + " " + f(0.5f) + " bone:b-arm-l add " + f(0.6f));
        file = r.save();

        r.open(file);
        r.done("skin-normalize 2,3,4,5"); // does not look at the vertices either
        r.done("skin-paint " + at(r, 3, 0) + " " + f(0.1f) + " bone:b-spine add " + f(0.4f)); // this does, for part 3
        r.step("extrude " + firstQuad(r.e.session, 3) + " " + f(0.1f));
        r.step("transform 2 " + f(0, 0, 0, -0.7f, 0.8f, 0, 0, 0, -15, 1, 1, 1));
        r.step("subdivide " + edge(r, 2, 0) + " " + f(0.5f));
        file = r.save();

        r.open(file);
        r.step("transform 1 " + f(0, 0, 0, 0, 1.7f, 0, 0, 0, 0, 1, 1, 1)); // bakes: every part is known from here on
        r.step(r.e.drag(r.e.uniqueOf(5, 0), 0.1f, 0, 0));
        r.step("inset " + firstQuad(r.e.session, 5) + " " + f(0.03f));
        r.done("socket-delete s-one");
        r.step("socket-add s-two 3");
        r.done("key-begin");
        r.step(r.e.drag(r.e.uniqueOf(2, 3), 0.1f, 0, 0));
        r.done("key-capture Third");
        r.done("bone-delete b-spine");
    }

    // ---- what a recording picks ---------------------------------------------------------------------

    /** Where a part's vertex is in the model, as three words: the middle of a dab. */
    private static String at(Recorder r, int part, int local) {
        float[] p = r.e.skin.modelPositions(part(r.e.session, part).id());
        return f(p[local * 3], p[local * 3 + 1], p[local * 3 + 2]);
    }

    /** The rows the pane makes of a selection of the viewport's vertices: those at these places of the part. */
    private static String rows(Recorder r, int part, int... locals) {
        int[] unique = new int[locals.length];
        for (int i = 0; i < unique.length; i++) unique[i] = r.e.uniqueOf(part, locals[i]);
        return r.e.rows(unique);
    }

    /** Two neighbours on the part's first quad. */
    private static String edge(Recorder r, int part, int from) {
        int[] loop = loop(r.e.session, firstQuad(r.e.session, part));
        return loop[from] + " " + loop[(from + 1) % loop.length];
    }

    private static int quadWithout(Recorder r, int part, int skip) {
        List<Integer> quads = new ArrayList<>();
        for (int face : faceIds(r.e.session, part)) if (loop(r.e.session, face).length == 4) quads.add(face);
        return quads.get(Math.min(skip, quads.size() - 1));
    }

    private static String f(float... values) {
        return joinBits(values).replace(',', ' ');
    }

    // ------------------------------------------------------------------------------------------------
    // The editor: a session, its sockets, and what the rigging pane does with them.

    private static final class Editor {
        private static final Set<String> MOVES = Set.of("drag", "scale");
        private static final Set<String> BAKES = Set.of("extrude", "inset", "subdivide", "split", "delete", "create",
                "mergev", "add", "duplicate", "merge", "remove", "transform", "parent", "show");

        private final HeadlessOmo.Session session;
        private final AttachmentStore sockets = new AttachmentStore();
        private final SkinAuthoring skin;
        private final SkinPosePalette palette;
        private int bakes;

        private Editor(Path file) {
            session = HeadlessOmo.open(file, sockets);
            skin = new SkinAuthoring(parts(), session.bones(), session.skins());
            palette = (SkinPosePalette) parts().getPartSkinSource();
            // The hook RigWiring sets, counted.
            parts().setBakeListener(() -> {
                bakes++;
                palette.partsBaked();
            });
        }

        private ModelPartManager parts() {
            return session.model().getPartManager();
        }

        private void save(Path target) throws IOException {
            HeadlessOmo.save(session, target, sockets);
        }

        /** Does a step; returns its line with the result, if it has one. */
        private String step(String line) {
            bakes = 0;
            String[] t = line.split(" ");
            String result;
            if (t[0].indexOf('-') > 0) {
                result = rig(t);
            } else {
                MeshStepsFixtureTest.applyLine(session, line, false);
                result = null;
                // Edits that make or lose vertices call the hook. Those that only move some do not, so the skins
                // would keep the places from before the move for the next transfer; they are told here.
                if (bakes == 0 && MOVES.contains(t[0])) palette.partsBaked();
                assertTrue(bakes > 0 || !BAKES.contains(t[0]), () -> "no bake: " + line);
            }
            session.bones().invalidate(); // HierarchySection.invalidateViewport
            // What the open pane asks for every frame.
            session.data().shapeKeys();
            session.data().groups();
            return result == null ? line : line + " = " + result;
        }

        // ---- picks -----------------------------------------------------------------------------------

        private int count(int part) {
            return skin.vertexCount(part(session, part).id());
        }

        /** The viewport's vertex a part's vertex became. */
        private int uniqueOf(int part, int local) {
            int soup = part(session, part).meshRange().toGlobalVertex(local);
            for (int u = 0; u < session.model().getUniqueVertexCount(); u++) {
                for (int s : Bridge.soupOfUnique(session, u)) if (s == soup) return u;
            }
            throw new AssertionError("no vertex " + local + " of part " + part);
        }

        private String rows(int... unique) {
            Collection<Integer> selection = new TreeSet<>();
            for (int u : unique) selection.add(u);
            Map<String, int[]> rows = session.data().localVertices(selection, new VertexDataAuthoring.IndexBridge() {
                @Override
                public int uniqueCount() {
                    return session.model().getUniqueVertexCount();
                }

                @Override
                public int[] soupOfUnique(int u) {
                    return Bridge.soupOfUnique(session, u);
                }
            });
            List<String> out = new ArrayList<>();
            rows.forEach((id, vertices) -> out.add(placeOf(session, id) + ":" + join(vertices)));
            return String.join(";", out);
        }

        private String drag(int vertex, float dx, float dy, float dz) {
            float[] unique = session.model().getAllUniqueVertexPositions();
            float[] to = {unique[vertex * 3] + dx, unique[vertex * 3 + 1] + dy, unique[vertex * 3 + 2] + dz};
            int[] corners = session.model().getMeshIndicesForUniqueVertex(vertex);
            float[] moved = new float[corners.length * 3];
            for (int i = 0; i < moved.length; i++) moved[i] = to[i % 3];
            return "drag " + vertex + " " + f(to) + " " + join(corners) + " " + joinBits(moved);
        }

        // ---- the pane's edits ------------------------------------------------------------------------

        private String rig(String[] t) {
            try {
                return switch (t[0].substring(0, t[0].indexOf('-'))) {
                    case "bone" -> bone(t);
                    case "socket" -> socket(t);
                    case "skin" -> String.valueOf(skin(t));
                    case "key" -> key(t);
                    case "group" -> group(t);
                    default -> throw new AssertionError("unknown step: " + String.join(" ", t));
                };
            } catch (RuntimeException e) {
                // The sections show the message and go on.
                if (!t[0].startsWith("key") && !t[0].startsWith("group")) throw e;
                return "refused";
            }
        }

        private String node(String text) {
            if (text.equals("-")) return null;
            String id = text.substring(text.indexOf(':') + 1);
            return text.startsWith("part:") ? part(session, Integer.parseInt(id)).id() : id;
        }

        /** HierarchySection, BoneEditorSection. */
        private String bone(String[] t) {
            var bones = session.bones();
            OMOFormat.BoneEntry b = bones.getById(t[1]);
            switch (t[0]) {
                case "bone-add" -> {
                    assertEquals(null, b);
                    String name = t[2].equals("*") ? "bone_" + (bones.size() + 1) : t[2];
                    bones.put(new OMOFormat.BoneEntry(t[1], name, node(t[3]), 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0));
                    return "ok";
                }
                case "bone-delete" -> {
                    return bones.remove(t[1]) ? "ok" : "refused";
                }
                case "bone-rename" -> bones.put(new OMOFormat.BoneEntry(b.id(), t[2], b.parentBoneId(),
                        b.originX(), b.originY(), b.originZ(), b.posX(), b.posY(), b.posZ(),
                        b.rotX(), b.rotY(), b.rotZ(), b.endpointX(), b.endpointY(), b.endpointZ()));
                case "bone-set" -> {
                    float[] v = floats(t, 2, 12);
                    bones.put(new OMOFormat.BoneEntry(b.id(), b.name(), b.parentBoneId(),
                            v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8], v[9], v[10], v[11]));
                }
                case "bone-parent" -> {
                    String to = node(t[2]);
                    if (to != null && (to.equals(b.id()) || isBoneDescendant(to, b.id()))) return "refused";
                    bones.put(new OMOFormat.BoneEntry(b.id(), b.name(), to,
                            b.originX(), b.originY(), b.originZ(), b.posX(), b.posY(), b.posZ(),
                            b.rotX(), b.rotY(), b.rotZ(), b.endpointX(), b.endpointY(), b.endpointZ()));
                    return "ok";
                }
                case "bone-bind" -> {
                    String partId = part(session, Integer.parseInt(t[2])).id();
                    snapBoneEndpointToPart(b, partId);
                    return parts().setPartParent(partId, b.id()) ? "ok" : "refused";
                }
                default -> throw new AssertionError("unknown step: " + t[0]);
            }
            return null;
        }

        private boolean isBoneDescendant(String candidate, String ancestorId) {
            OMOFormat.BoneEntry walker = session.bones().getById(candidate);
            Set<String> visited = new HashSet<>();
            while (walker != null) {
                if (walker.id().equals(ancestorId)) return true;
                if (!visited.add(walker.id())) return false;
                if (walker.parentBoneId() == null) return false;
                walker = session.bones().getById(walker.parentBoneId());
            }
            return false;
        }

        private void snapBoneEndpointToPart(OMOFormat.BoneEntry bone, String partId) {
            ModelPartDescriptor part = parts().getPartById(partId).orElseThrow();
            Vector3f partPivot = parts().getEffectiveWorldMatrix(partId).transformPosition(new Vector3f());
            Matrix4f headWorld = session.bones().getWorldTransform(bone.id());
            Vector3f endpoint = new Matrix4f(headWorld).invert().transformPosition(new Vector3f(partPivot));
            session.bones().put(new OMOFormat.BoneEntry(bone.id(), bone.name(), bone.parentBoneId(),
                    bone.originX(), bone.originY(), bone.originZ(), bone.posX(), bone.posY(), bone.posZ(),
                    bone.rotX(), bone.rotY(), bone.rotZ(), endpoint.x, endpoint.y, endpoint.z));
            PartTransform at = part.transform();
            parts().setPartTransform(partId, new PartTransform(at.origin(), new Vector3f(0, 0, 0),
                    new Vector3f(at.rotation()), new Vector3f(at.scale())));
        }

        /** HierarchySection.onSocketAdded, AttachmentEditorSection, FaceMaterialSection.handleAddSocket. */
        private String socket(String[] t) {
            OMOFormat.AttachmentPointEntry s = sockets.getById(t[1]);
            switch (t[0]) {
                case "socket-add" -> {
                    String partId = null, partName = null;
                    Vector3f pos = new Vector3f();
                    if (!t[2].equals("-")) {
                        ModelPartDescriptor p = part(session, Integer.parseInt(t[2]));
                        partId = p.id();
                        partName = p.name();
                        pos = parts().getEffectiveWorldMatrix(partId).transformPosition(new Vector3f());
                    }
                    sockets.put(new OMOFormat.AttachmentPointEntry(t[1], "socket_" + (sockets.size() + 1), partId, partName,
                            pos.x, pos.y, pos.z, 0f, 0f, 0f));
                }
                case "socket-face" -> addSocketOnFace(t[1], Integer.parseInt(t[2]));
                case "socket-rename" -> sockets.put(new OMOFormat.AttachmentPointEntry(s.id(), t[2],
                        s.parentPartId(), s.parentPartName(), s.posX(), s.posY(), s.posZ(),
                        s.rotX(), s.rotY(), s.rotZ(), s.scaleX(), s.scaleY(), s.scaleZ()));
                case "socket-set" -> {
                    float[] v = floats(t, 2, 9);
                    sockets.put(new OMOFormat.AttachmentPointEntry(s.id(), s.name(), s.parentPartId(), s.parentPartName(),
                            v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8]));
                }
                case "socket-parent" -> {
                    ModelPartDescriptor p = t[2].equals("-") ? null : part(session, Integer.parseInt(t[2]));
                    sockets.put(new OMOFormat.AttachmentPointEntry(s.id(), s.name(),
                            p == null ? null : p.id(), p == null ? null : p.name(), s.posX(), s.posY(), s.posZ(),
                            s.rotX(), s.rotY(), s.rotZ(), s.scaleX(), s.scaleY(), s.scaleZ()));
                }
                case "socket-delete" -> {
                    return sockets.remove(t[1]) ? "ok" : "refused";
                }
                default -> throw new AssertionError("unknown step: " + t[0]);
            }
            return null;
        }

        private void addSocketOnFace(String id, int faceId) {
            FaceExtractor.FaceExtractionResult faceData = session.model().extractFaceData();
            assertTrue(faceId >= 0 && faceId < faceData.faceCount());
            int startFloat = faceData.faceOffsets()[faceId];
            int vertexCount = faceData.verticesPerFace()[faceId];
            assertTrue(vertexCount >= 3);
            float[] facePositions = new float[vertexCount * 3];
            System.arraycopy(faceData.positions(), startFloat, facePositions, 0, vertexCount * 3);
            Vector3f center = new Vector3f();
            for (int v = 0; v < vertexCount; v++) {
                center.add(facePositions[v * 3], facePositions[v * 3 + 1], facePositions[v * 3 + 2]);
            }
            center.div(vertexCount);
            Vector3f n = FaceProjectionUtil.computeRobustFaceNormal(facePositions, vertexCount);
            float rotX = (float) Math.toDegrees(Math.atan2(-n.y, n.z));
            float rotY = (float) Math.toDegrees(Math.atan2(n.x, Math.sqrt(n.y * n.y + n.z * n.z)));
            var host = parts().getPartForFace(faceId);
            sockets.put(new OMOFormat.AttachmentPointEntry(id, uniqueSocketName("socket_face_" + faceId),
                    host.map(ModelPartDescriptor::id).orElse(null), host.map(ModelPartDescriptor::name).orElse(null),
                    center.x, center.y, center.z, rotX, rotY, 0f));
        }

        private String uniqueSocketName(String baseName) {
            Set<String> taken = new HashSet<>();
            for (var p : sockets.getPoints()) taken.add(p.name().toLowerCase());
            if (!taken.contains(baseName.toLowerCase())) return baseName;
            for (int i = 2; ; i++) {
                String candidate = baseName + "_" + i;
                if (!taken.contains(candidate.toLowerCase())) return candidate;
            }
        }

        /** SkinSection, WeightPaintController. */
        private int skin(String[] t) {
            List<String> ids = new ArrayList<>();
            if (!t[0].equals("skin-paint")) for (int place : ints(t[1])) ids.add(part(session, place).id());
            return switch (t[0]) {
                case "skin-auto" -> skin.autoWeights(ids, List.of(t[2].split(",")), floatBit(t[3]), floatBit(t[4]),
                        Integer.parseInt(t[5]));
                case "skin-normalize" -> skin.normalize(ids);
                case "skin-prune" -> skin.prune(ids, floatBit(t[2]));
                case "skin-clear" -> skin.clear(ids);
                case "skin-mirror" -> skin.mirror(ids, Integer.parseInt(t[2]), Integer.parseInt(t[3]), floatBit(t[4]));
                case "skin-paint" -> skin.paint(skin.partIds(), floatBit(t[1]), floatBit(t[2]), floatBit(t[3]),
                        floatBit(t[4]), node(t[5]), Skin.PaintMode.valueOf(t[6].toUpperCase(Locale.ROOT)), floatBit(t[7]));
                default -> throw new AssertionError("unknown step: " + t[0]);
            };
        }

        /** ShapeKeysSection. */
        private String key(String[] t) {
            VertexDataAuthoring data = session.data();
            switch (t[0]) {
                case "key-begin" -> data.beginCapture();
                case "key-cancel" -> data.cancelCapture();
                case "key-capture", "key-replace" -> {
                    Map<String, PartMeshRebuilder.PartGeometry> basis = data.basisGeometry();
                    boolean replace = t[0].equals("key-replace"); // the MCP tool's "replace"
                    String name = t[1];
                    for (int i = 1; !replace && data.shapeKeys().indexOf(name) >= 0; i++) {
                        name = t[1] + "." + String.format("%03d", i);
                    }
                    int index = data.finishCapture(name, replace);
                    // BasisRestore.apply
                    for (Map.Entry<String, PartMeshRebuilder.PartGeometry> e : basis.entrySet()) {
                        assertTrue(parts().replacePartGeometry(e.getKey(), e.getValue()));
                    }
                    OMOFormat.MorphData key = data.shapeKeys().morphs().get(index);
                    return key.name() + " "
                            + com.openmason.main.systems.skeleton.vertexdata.ShapeKeyStore.rowCount(key);
                }
                case "key-rename" -> data.renameShapeKey(t[1], t[2]);
                case "key-default" -> data.edit("Shape Key Default",
                        () -> data.shapeKeys().setParams(t[1], floatBit(t[2]), null, null));
                case "key-range" -> {
                    float lo = floatBit(t[2]), hi = floatBit(t[3]);
                    OMOFormat.MorphData key = data.shapeKeys().get(t[1]);
                    data.edit("Shape Key Range", () -> {
                        float d = Math.max(lo, Math.min(hi, key.defaultWeight()));
                        data.shapeKeys().setParams(key.name(), d, lo, hi);
                    });
                }
                case "key-move" -> data.edit("Move Shape Key",
                        () -> data.shapeKeys().move(t[1], Integer.parseInt(t[2])));
                case "key-remove" -> data.edit("Remove Shape Key", () -> data.shapeKeys().remove(t[1]));
                default -> throw new AssertionError("unknown step: " + t[0]);
            }
            return "ok";
        }

        /** VertexGroupsSection. */
        private String group(String[] t) {
            VertexDataAuthoring data = session.data();
            int[] n = new int[1];
            switch (t[0]) {
                case "group-add" -> data.edit("New Vertex Group", () -> {
                    data.groups().add(t[1]);
                    rowsOf(t[3]).forEach((id, v) -> n[0] += data.groups().assign(t[1], id, v, floatBit(t[2]), null));
                });
                case "group-assign" -> {
                    data.edit("Assign Vertex Group", () -> rowsOf(t[3]).forEach(
                            (id, v) -> n[0] += data.groups().assign(t[1], id, v, floatBit(t[2]), null)));
                    return String.valueOf(n[0]);
                }
                case "group-unassign" -> {
                    data.edit("Remove From Vertex Group", () -> rowsOf(t[2]).forEach(
                            (id, v) -> n[0] += data.groups().unassign(t[1], id, v)));
                    return String.valueOf(n[0]);
                }
                case "group-rename" -> data.renameGroup(t[1], t[2]);
                case "group-move" -> data.edit("Move Vertex Group",
                        () -> data.groups().move(t[1], Integer.parseInt(t[2])));
                case "group-remove" -> data.edit("Delete Vertex Group", () -> data.groups().remove(t[1]));
                default -> throw new AssertionError("unknown step: " + t[0]);
            }
            return "ok";
        }

        /** {@code place:v,v;place:v} in the line's order. */
        private Map<String, int[]> rowsOf(String text) {
            Map<String, int[]> out = new LinkedHashMap<>();
            if (text.equals("-")) return out;
            for (String each : text.split(";")) {
                int colon = each.indexOf(':');
                out.put(part(session, Integer.parseInt(each.substring(0, colon))).id(), ints(each.substring(colon + 1)));
            }
            return out;
        }

        private static float[] floats(String[] t, int from, int count) {
            assertEquals(from + count, t.length, Arrays.toString(t));
            float[] out = new float[count];
            for (int i = 0; i < count; i++) out[i] = floatBit(t[from + i]);
            return out;
        }
    }

    /** ViewportController.getVertexIndexBridge. */
    private static final class Bridge {
        private static int[] soupOfUnique(HeadlessOmo.Session session, int unique) {
            int[] mesh = session.model().getMeshIndicesForUniqueVertex(unique);
            if (mesh == null) return new int[0];
            Set<Integer> soup = new LinkedHashSet<>();
            for (int corner : mesh) {
                for (int s : session.model().getPartManager().resolveCombinedVertex(corner)) soup.add(s);
            }
            return soup.stream().mapToInt(Integer::intValue).toArray();
        }
    }
}
