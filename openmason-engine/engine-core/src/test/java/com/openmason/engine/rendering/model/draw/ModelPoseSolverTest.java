package com.openmason.engine.rendering.model.draw;

import com.openmason.engine.anim.AnimClipDocument;
import com.openmason.engine.entity.model.EntityGeometry;
import com.openmason.engine.rig.CendaRig;
import com.openmason.engine.rig.JointPalette;
import com.openmason.engine.rig.RigClip;
import com.openmason.engine.testing.ModelInCode;
import org.joml.Matrix4f;
import org.joml.Vector3f;
import org.junit.jupiter.api.BeforeEach;
import org.junit.jupiter.api.Test;

import java.util.List;

import static org.junit.jupiter.api.Assertions.assertSame;
import static org.junit.jupiter.api.Assertions.assertArrayEquals;
import static org.junit.jupiter.api.Assertions.assertNotNull;
import static org.junit.jupiter.api.Assertions.assertNull;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/** Posing a model by {@link ClipLayers}. */
class ModelPoseSolverTest {

    @BeforeEach
    void library() {
        assumeTrue(CendaRig.isAvailable(), CendaRig.unavailableReason());
    }

    /** An arm that turns about (0, 1, 0), the hand on it, a socket in the hand. */
    private static EntityGeometry figure() {
        return new ModelInCode().part("arm", null, new Vector3f(0, 1, 0)).square(0, 0, 0, 1)
            .part("hand", "arm", new Vector3f()).square(0, 1, 0, 1).socket("grip", "hand", new Vector3f(0, 0, 1)).load();
    }

    private static RigClip turn(float x, float y) {
        return ModelInCode.pose("arm", new Vector3f(), new Vector3f(x, y, 0));
    }

    private static Matrix4f skin(EntityGeometry g, ClipLayers layers, Matrix4f base, int joint) {
        return ModelPoseSolver.pose(g, layers, base, 0f, 0f, null, new JointPalette()).skinMatrix(joint, new Matrix4f());
    }

    @Test
    void atRestEveryPartIsAtTheBase() {
        Matrix4f base = new Matrix4f().translate(3, 4, 5);
        for (int joint = 0; joint < 2; joint++) {
            assertTrue(skin(figure(), ClipLayers.REST, base, joint).equals(base, 1e-5f));
            assertTrue(skin(figure(), null, base, joint).equals(base, 1e-5f));
        }
    }

    @Test
    void aChildRidesItsParent() {
        Matrix4f turned = new Matrix4f().translate(0, 1, 0).rotateX((float) Math.toRadians(90)).translate(0, -1, 0);
        ClipLayers swing = ClipLayers.single(turn(90, 0), 0.5f);
        for (int joint = 0; joint < 2; joint++) {
            assertTrue(skin(figure(), swing, new Matrix4f(), joint).equals(turned, 1e-5f), "joint " + joint);
        }
    }

    @Test
    void overlaysCountByTheirWeight() {
        ClipLayers none = new ClipLayers(null, 0f, List.of(new ClipLayers.Overlay(turn(0, 45), 0.5f, 0f),
            new ClipLayers.Overlay(null, 0.5f, 1f)));
        assertTrue(skin(figure(), none, new Matrix4f(), 0).equals(new Matrix4f(), 1e-5f));
        ClipLayers full = new ClipLayers(null, 0f, List.of(new ClipLayers.Overlay(turn(0, 45), 0.5f, 1f)));
        assertTrue(skin(figure(), full, new Matrix4f(), 0).equals(new Matrix4f().rotateY((float) Math.toRadians(45)), 1e-4f));
    }

    @Test
    void codeTurnsAJointByName() {
        JointPalette pose = ModelPoseSolver.pose(figure(), null, new Matrix4f(), 0f, 0f,
            name -> name.equals("hand") ? new Vector3f(0, 90, 0) : null, new JointPalette());
        assertTrue(pose.skinMatrix(0, new Matrix4f()).equals(new Matrix4f(), 1e-5f));
        assertTrue(pose.skinMatrix(1, new Matrix4f()).equals(new Matrix4f().rotateY((float) Math.toRadians(90)), 1e-5f));
    }

    @Test
    void clipsKeyTheShapeKeysLayerByLayer() {
        assertNull(ModelPoseSolver.morphWeights(figure(), ClipLayers.REST, null), "a model without them");
        EntityGeometry face = new ModelInCode().part("face").square(0, 0, 0, 1)
            .shapeKey("smile", 0, 1, new int[]{1}, new float[]{0, 1, 0}, null)
            .shapeKey("blink", 0, 1, new int[]{2}, new float[]{0, 1, 0}, null).load();
        RigClip talk = keying("smile", 0f, 1f), blink = keying("blink", 1f, 1f);
        assertArrayEquals(new float[]{0f, 0f}, ModelPoseSolver.morphWeights(face, null, null));
        float[] out = new float[2];
        assertSame(out, ModelPoseSolver.morphWeights(face,
            new ClipLayers(talk, 0.5f, List.of(new ClipLayers.Overlay(blink, 0.2f, 0.5f))), out));
        assertArrayEquals(new float[]{0.5f, 0.5f}, out, 1e-6f);
    }

    /** A clip that takes a shape key from one weight to another in a second. */
    private static RigClip keying(String key, float from, float to) {
        AnimClipDocument doc = ModelInCode.clip(1f, false);
        doc.setMorphTrack(new AnimClipDocument.Curve(key,
            List.of(AnimClipDocument.CurveKey.linear(0f, from), AnimClipDocument.CurveKey.linear(1f, to))));
        return RigClip.of(doc);
    }

    @Test
    void aSocketFollowsItsHost() {
        EntityGeometry g = figure();
        ClipLayers turn = ClipLayers.single(turn(0, 90), 0.25f);
        Matrix4f grip = ModelPoseSolver.socketWorldMatrix(g, turn, new Matrix4f(), 0f, 0f, "GRIP", new Matrix4f());
        assertNotNull(grip);
        assertTrue(grip.transformPosition(new Vector3f()).equals(new Vector3f(1, 0, 0), 1e-4f));
        assertNull(ModelPoseSolver.socketWorldMatrix(g, turn, new Matrix4f(), 0f, 0f, "missing", new Matrix4f()));
        assertNull(ModelPoseSolver.socketWorldMatrix(null, turn, new Matrix4f(), 0f, 0f, "grip", new Matrix4f()));
    }
}
