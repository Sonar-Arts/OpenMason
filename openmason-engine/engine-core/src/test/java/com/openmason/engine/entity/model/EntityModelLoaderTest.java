package com.openmason.engine.entity.model;

import com.openmason.engine.rendering.model.draw.ClipLayers;
import com.openmason.engine.rendering.model.draw.ModelPoseSolver;
import com.openmason.engine.rig.CendaRig;
import com.openmason.engine.rig.JointPalette;
import com.openmason.engine.rig.Rig;
import com.openmason.engine.rig.RigPoser;
import com.openmason.engine.testing.ModelInCode;
import org.joml.Matrix4f;
import org.joml.Vector3f;
import org.junit.jupiter.api.BeforeEach;
import org.junit.jupiter.api.Test;

import java.io.IOException;
import java.util.List;
import java.util.Set;

import static org.junit.jupiter.api.Assertions.assertArrayEquals;
import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertFalse;
import static org.junit.jupiter.api.Assertions.assertNotEquals;
import static org.junit.jupiter.api.Assertions.assertNull;
import static org.junit.jupiter.api.Assertions.assertSame;
import static org.junit.jupiter.api.Assertions.assertThrows;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/** The handle on a loaded model says what the native one has; how a model loads is ctest {@code model_load}'s. */
class EntityModelLoaderTest {

    @BeforeEach
    void library() {
        assumeTrue(CendaRig.isAvailable(), CendaRig.unavailableReason());
    }

    /** A body, and an arm one unit up with a colour of its own; a hand on the arm. */
    private static ModelInCode figure() {
        return new ModelInCode().part("body").square(3, 0, 0, 0.5f)
            .part("arm", "body", new Vector3f(0, 1, 0)).square(7, 2, 0, 0.25f)
            .color(7, 0.5f, 0.25f, 1f).socket("Hand", "arm", new Vector3f(2, 0, 0));
    }

    @Test
    void aHandleSaysWhatTheModelHas() {
        EntityGeometry g = figure().load();
        assertEquals(8, g.vertexCount());
        assertEquals(24, g.vertices().length);
        assertArrayEquals(new int[]{0, 1, 2, 0, 2, 3, 4, 5, 6, 4, 6, 7}, g.indices());
        assertEquals(16, g.texCoords().length);
        assertNull(g.normals(), "every face is flat");

        assertEquals(List.of("body", "arm"), g.parts().stream().map(EntityPart::name).toList());
        assertEquals(new Vector3f(0, 1, 0), g.parts().get(1).restOrigin());
        assertTrue(g.parts().get(1).visible());
        assertEquals(List.of(new EntityFace(1, 7, 6, 6)), g.faces(1));

        assertEquals(Set.of(7), g.materials().keySet(), "a material without a look is none");
        MaterialImage look = g.materials().get(7);
        assertArrayEquals(new byte[]{-1, -1, -1, -1}, look.rgba());
        assertArrayEquals(new float[]{0.5f, 0.25f, 1f, 1f}, look.baseColor());

        EntityAttachmentPoint hand = g.attachmentPoints().getFirst();
        assertEquals("Hand", hand.name());
        assertEquals("arm", hand.parentPartId());
        assertEquals(1, g.sockets().info(g.sockets().find("hand")).joint());
        assertSame(g.sockets(), g.sockets());

        assertEquals(-0.5f, g.restMinY());
        assertArrayEquals(new float[]{-0.5f, -0.5f, 0, 2.25f, 0.5f, 0}, g.restBox());
        assertEquals(1, g.rig().find("arm"));
        assertNotEquals(g, figure().load(), "a model is only itself");
    }

    @Test
    void aBoxFollowsAPose() {
        EntityGeometry g = figure().load();
        JointPalette pose = ModelPoseSolver.pose(g, ClipLayers.single(ModelInCode.pose("arm", new Vector3f(0, 3, 0), new Vector3f()), 0),
            new Matrix4f(), 0, 0, null, new JointPalette());
        assertArrayEquals(new float[]{-0.5f, -0.5f, 0, 2.25f, 3.25f, 0}, g.posedBox(pose), 1e-6f);
        assertEquals(g.vertices()[13] + 3, g.posedVertices(pose)[13], 1e-6f, "a vertex of the arm");
        assertThrows(IllegalArgumentException.class, () -> g.posedBox(JointPalette.single(new Matrix4f())));
    }

    /** What a model handed out is good for as long as somebody has it. */
    @Test
    void aRigKeepsItsModelAlive() throws InterruptedException {
        Rig rig = figure().load().rig();
        MaterialImage look = figure().load().materials().get(7);
        for (int i = 0; i < 5; i++) {
            System.gc();
            Thread.sleep(10);
        }
        rig.close(); // it is the model's, not ours
        JointPalette pose = RigPoser.local().poseLocals(rig, null, null, new JointPalette());
        assertEquals(2, pose.count());
        assertEquals("arm", rig.joints().get(1).name());
        assertEquals(-1, look.rgba()[0]);
    }

    @Test
    void anEntityHasItsVariantsAndClips() throws IOException {
        byte[] omo = figure().omo();
        EntityAsset asset = EntityModelLoader.build(new EntityModelSource("test:figure", null, omo,
            java.util.Map.of("Red", omo), java.util.Map.of(), null, null, null));
        assertEquals("test:figure", asset.objectId());
        assertSame(asset.variants().get("Red"), asset.geometryFor("red"));
        assertSame(asset.variants().get("Default"), asset.geometryFor("no such one"));
        assertNull(asset.clipFor("Idle"));
        assertFalse(asset.hasCharacter());
        assertThrows(IOException.class, () -> EntityModelLoader.geometry(new byte[]{1, 2, 3}));
        byte[] empty = new ModelInCode().part("empty").omo();
        assertTrue(assertThrows(IOException.class, () -> EntityModelLoader.geometry(empty)).getMessage().contains("no mesh"));
    }
}
