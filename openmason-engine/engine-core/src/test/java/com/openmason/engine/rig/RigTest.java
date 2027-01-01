package com.openmason.engine.rig;

import com.openmason.engine.anim.AnimClipDocument;
import com.openmason.engine.animgraph.AnimGraph;
import com.openmason.engine.animgraph.AnimGraphInstance;
import com.openmason.engine.anim.AnimClipDocument.CurveKey;
import com.openmason.engine.entity.model.EntityGeometry;
import com.openmason.engine.format.oma.AnimLayerMeta;
import com.openmason.engine.testing.ModelInCode;
import org.joml.Matrix4f;
import org.joml.Vector3f;
import org.junit.jupiter.api.BeforeEach;
import org.junit.jupiter.api.Test;

import java.lang.management.ManagementFactory;
import java.lang.reflect.Method;
import java.util.List;

import static org.junit.jupiter.api.Assertions.assertArrayEquals;
import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertFalse;
import static org.junit.jupiter.api.Assertions.assertSame;
import static org.junit.jupiter.api.Assertions.assertThrows;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/** The rig bindings pass on what they are given; what comes of it is the ctests' ({@code rig}, {@code morph}, {@code anim_clip}). */
class RigTest {

    @BeforeEach
    void library() {
        assumeTrue(CendaRig.isAvailable(), CendaRig.unavailableReason());
    }

    /** A bone of unit length, and the part "hand" on its tip. */
    private static Rig arm() {
        return Rig.create(List.of(
            RigJoint.bone("b", "forearm", -1, true, new Vector3f(), new Vector3f(), new Vector3f(), new Vector3f(0, 1, 0)),
            RigJoint.part("h", "hand", 0, true, new Vector3f(), new Vector3f(), new Vector3f(), new Vector3f(1))));
    }

    private static Vector3f hand(JointPalette pose) {
        return pose.worldMatrix(1, new Matrix4f()).getTranslation(new Vector3f());
    }

    @Test
    void aClipPosesARig() {
        try (Rig rig = arm()) {
            assertEquals(1, rig.find("HAND"));
            assertEquals(2, rig.jointCount());
            RigClip bend = ModelInCode.pose("b", new Vector3f(), new Vector3f(0, 0, 90));
            JointPalette pose = new JointPalette();
            RigPoser poser = new RigPoser();
            poser.pose(rig, bend, 0f, List.of(), new Matrix4f().translation(5, 0, 0), pose);
            assertTrue(hand(pose).equals(new Vector3f(4, 0, 0), 1e-5f), hand(pose).toString());
            // Half an overlay over rest, and a turn of the code's own.
            poser.pose(rig, null, 0f, List.of(new RigPoser.Overlay(bend, 1f, 0f), new RigPoser.Overlay(null, 0f, 1f)), null, pose);
            assertTrue(hand(pose).equals(new Vector3f(0, 1, 0), 1e-5f));
            poser.extra(0, 0f, 0f, 0f, 0f, -90f).pose(rig, null, 0f, List.of(), null, pose);
            assertTrue(hand(pose).equals(new Vector3f(1, 0, 0), 1e-5f), hand(pose).toString());
        }
    }

    @Test
    void aClipKeepsWhatItsDocumentSays() throws Exception {
        AnimClipDocument doc = ModelInCode.clip(2f, true);
        doc.setName("wave");
        doc.setLayerType(AnimLayerMeta.LayerType.OVERLAY);
        doc.setHeader(new AnimClipDocument.Header(24f, 2f, true, true, 0.5f, 0.25f, 3));
        doc.setMask(List.of("hand"));
        RigClip clip = RigClip.of(doc);
        assertEquals("wave", clip.name());
        assertEquals(24f, clip.fps());
        assertEquals(new AnimLayerMeta(AnimLayerMeta.LayerType.OVERLAY, List.of("hand"), 0.5f, 0.25f, 3), clip.layer());
        assertEquals(0.5f, clip.weightAt(0.25f), 1e-6f);
        assertSame(clip, clip.looping(true));
        RigClip once = clip.looping(false);
        assertFalse(once.loop());
        assertTrue(clip.weightAt(1.95f) == 1f && once.weightAt(1.95f) < 1f, "only a clip that ends fades out");
        try (Rig rig = arm()) {
            assertEquals(List.of("tail"), ModelInCode.pose("tail", new Vector3f(), new Vector3f()).unboundTracks(rig));
            assertEquals(List.of(), ModelInCode.pose("FOREARM", new Vector3f(), new Vector3f()).unboundTracks(rig));
        }
    }

    @Test
    void clipsKeyTheShapeKeysOfAModel() {
        EntityGeometry g = new ModelInCode().part("face").square(0, 0, 0, 1)
            .shapeKey("smile", 0, 1, new int[]{1}, new float[]{0, 1, 0}, null)
            .shapeKey("blink", 0, 1, new int[]{2}, new float[]{0, 1, 0}, null).load();
        assertEquals(2, g.rig().morphCount());
        assertEquals("blink", g.rig().morphName(1));
        AnimClipDocument talk = ModelInCode.clip(1f, false);
        talk.setMorphTrack(new AnimClipDocument.Curve("smile", List.of(CurveKey.linear(0f, 0f), CurveKey.linear(1f, 1f))));
        float[] weights = {9f, 9f};
        assertEquals(2, new RigPoser().morphWeights(g.rig(), RigClip.of(talk), 0.25f, null, weights));
        assertArrayEquals(new float[]{0.25f, 0f}, weights);
    }

    @Test
    void aGraphSaysTheWeightsOfItsShapeKeys() throws Exception {
        EntityGeometry g = new ModelInCode().part("face").square(0, 0, 0, 1)
            .shapeKey("smile", 0, 1, new int[]{1}, new float[]{0, 1, 0}, null)
            .shapeKey("blink", 0, 1, new int[]{2}, new float[]{0, 1, 0}, null).load();
        AnimClipDocument talk = ModelInCode.clip(1f, false);
        talk.setMorphTrack(new AnimClipDocument.Curve("smile", List.of(CurveKey.linear(0f, 0f), CurveKey.linear(1f, 1f))));
        try (AnimGraph graph = AnimGraph.read("""
                {"format": "omanimgraph", "version": "1.0", "slots": ["talk"], "root": "c",
                 "nodes": [{"id": "c", "type": "clip", "slot": "talk"}]}
                """); AnimGraphInstance playing = AnimGraphInstance.create(graph, g.rig(), null)) {
            playing.bindSlot("talk", talk);
            JointPalette pose = new JointPalette();
            playing.evaluate(0f, null, pose);
            playing.evaluate(0.5f, null, pose);
            float[] weights = {9f, 9f};
            assertEquals(2, playing.morphWeights(AnimGraphInstance.VIEW_BODY, null));
            assertEquals(2, playing.morphWeights(AnimGraphInstance.VIEW_BODY, weights));
            assertArrayEquals(new float[]{0.5f, 0f}, weights, 1e-5f);
        }
    }

    @Test
    void aFrameIsOneAllocationFreeCall() throws Exception {
        Method meter = Class.forName("com.sun.management.ThreadMXBean").getMethod("getCurrentThreadAllocatedBytes");
        try (Rig rig = arm(); PoseWorkspace slots = PoseWorkspace.create(rig, 2); Inertializer fade = Inertializer.create(rig)) {
            RigClip a = ModelInCode.pose("b", new Vector3f(), new Vector3f(0, 30, 0));
            RigClip b = ModelInCode.pose("h", new Vector3f(), new Vector3f(0, -20, 0));
            PoseProgram program = new PoseProgram();
            JointPalette pose = new JointPalette();
            RigPoser poser = new RigPoser();
            Matrix4f base = new Matrix4f().translate(1, 2, 3);
            Runnable frame = () -> {
                program.clear().rest(1).sample(1, b, 0.4f, 0).sample(0, a, 0.25f, PoseProgram.DRIVE_ALL)
                    .inertialize(0, fade, 1f / 60f);
                poser.clearExtras().extra(1, 10f, 5f, 0f, 0f, 0f).evaluate(slots, program, 0, base, pose);
            };
            for (int i = 0; i < 2000; i++) frame.run(); // compiled, and every buffer has grown
            long before = (long) meter.invoke(ManagementFactory.getThreadMXBean());
            assumeTrue(before >= 0, "allocation metering unsupported");
            for (int i = 0; i < 1000; i++) frame.run();
            long allocated = (long) meter.invoke(ManagementFactory.getThreadMXBean()) - before;
            assertTrue(allocated < 16 * 1024, "1000 frames allocated " + allocated + " bytes");
        }
    }

    /** A program names its clips by address: they stay as long as it does. */
    @Test
    void aProgramKeepsItsClips() throws InterruptedException {
        try (Rig rig = arm(); PoseWorkspace slots = PoseWorkspace.create(rig, 1)) {
            PoseProgram program = new PoseProgram().sample(0, ModelInCode.pose("b", new Vector3f(), new Vector3f(0, 0, 90)), 0f, 0);
            for (int i = 0; i < 5; i++) {
                System.gc();
                Thread.sleep(10);
            }
            JointPalette pose = new RigPoser().evaluate(slots, program, 0, null, new JointPalette());
            assertTrue(hand(pose).equals(new Vector3f(-1, 0, 0), 1e-5f), hand(pose).toString());
        }
    }

    @Test
    void whatIsRefusedThrows() {
        assertThrows(IllegalArgumentException.class, () -> Rig.create(List.of()));
        Rig rig = arm();
        assertEquals(-1, rig.find("missing"));
        assertThrows(IllegalArgumentException.class, () -> PoseWorkspace.create(rig, 0));
        try (PoseWorkspace slots = PoseWorkspace.create(rig, 1); BoneMask mask = BoneMask.create(rig, 0.5f)) {
            assertArrayEquals(new float[]{0.5f, 0.5f}, mask.weights());
            JointPalette pose = new JointPalette();
            RigPoser poser = new RigPoser();
            assertThrows(IllegalArgumentException.class, () -> poser.evaluate(slots, new PoseProgram().rest(7), 0, null, pose));
            assertThrows(IllegalArgumentException.class, () -> poser.poseLocals(rig, new float[9], null, pose));
            assertThrows(IllegalArgumentException.class, () -> poser.extra(7, 1f, 0f, 0f, 0f, 0f).pose(rig, null, 0f, List.of(), null, pose));
        }
        rig.close();
        rig.close();
        assertThrows(IllegalStateException.class, () -> rig.find("hand"));
    }

    @Test
    void aChangeOfClipFadesThroughAProgram() {
        try (Rig rig = arm(); PoseWorkspace slots = PoseWorkspace.create(rig, 1); Inertializer fade = Inertializer.create(rig)) {
            RigClip from = ModelInCode.pose("b", new Vector3f(), new Vector3f(0, 0, 90)), to = ModelInCode.pose("b", new Vector3f(), new Vector3f());
            PoseProgram program = new PoseProgram();
            JointPalette pose = new JointPalette();
            RigPoser poser = new RigPoser();
            for (int i = 0; i < 3; i++) {
                poser.evaluate(slots, program.clear().sample(0, from, 0f, PoseProgram.DRIVE_ALL).inertialize(0, fade, 0.02f), 0, null, pose);
            }
            fade.request(0.2f);
            poser.evaluate(slots, program.clear().sample(0, to, 0f, PoseProgram.DRIVE_ALL).inertialize(0, fade, 0.02f), 0, null, pose);
            assertTrue(hand(pose).x < -0.8f && fade.active(), "it starts where it was: " + hand(pose));
            for (int i = 0; i < 12; i++) {
                poser.evaluate(slots, program.clear().sample(0, to, 0f, PoseProgram.DRIVE_ALL).inertialize(0, fade, 0.02f), 0, null, pose);
            }
            assertTrue(hand(pose).equals(new Vector3f(0, 1, 0), 1e-5f) && !fade.active());
            poser.evaluate(slots, program.clear().rest(0), 0, null, pose);
            assertTrue(hand(pose).equals(new Vector3f(0, 1, 0), 1e-5f));
        }
    }
}
