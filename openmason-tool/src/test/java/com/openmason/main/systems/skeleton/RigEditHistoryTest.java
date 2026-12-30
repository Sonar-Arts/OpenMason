package com.openmason.main.systems.skeleton;

import com.openmason.engine.format.omo.OMOFormat;
import org.joml.Vector3f;
import org.junit.jupiter.api.Test;

import java.util.List;
import java.util.concurrent.atomic.AtomicInteger;

import static org.junit.jupiter.api.Assertions.*;

/**
 * OpenMason #165 rig-revamp gaps: skin-weight history steps fire the model's dirty callback; bone and socket edits notify their edit
 * listeners (the model state dirties itself there) but loading a model does not.
 */
class RigEditHistoryTest {

    private static OMOFormat.BoneEntry bone(String id, float endY) {
        return new OMOFormat.BoneEntry(id, id, null, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, endY, 0);
    }

    @Test
    void skinHistoryStepsDirtyTheModel() {
        SkinStore skins = new SkinStore();
        SkinCommandHistory history = new SkinCommandHistory(skins);
        AtomicInteger dirty = new AtomicInteger();
        history.setOnChange(dirty::incrementAndGet);
        history.record("nothing", () -> { });
        assertEquals(0, dirty.get(), "an edit that changes nothing is not recorded");
        history.record("bind", () -> skins.ensureSkin("body", new float[] {0, 0, 0, 1, 0, 0}, null));
        assertEquals(1, dirty.get());
        assertTrue(history.undo());
        assertTrue(history.redo());
        assertEquals(3, dirty.get());
        assertEquals(List.of("body"), skins.partIds());
    }

    @Test
    void boneEditsNotifyButLoadingDoesNot() {
        BoneStore bones = new BoneStore();
        AtomicInteger edits = new AtomicInteger();
        bones.addEditListener(edits::incrementAndGet);
        bones.load(List.of(bone("arm", 1f), bone("leg", 1f)));
        assertEquals(0, edits.get(), "opening a model is not an edit");
        assertEquals(2, bones.getBones().size());
        bones.put(bone("arm", 1f));
        assertEquals(0, edits.get(), "putting the same bone back changes nothing");
        bones.put(bone("arm", 2f));
        bones.editLocal("leg", new Vector3f(0, 1, 0), null);
        bones.remove("leg");
        assertEquals(3, edits.get());
        List<OMOFormat.BoneEntry> before = List.copyOf(bones.getBones());
        bones.clear();
        bones.setBones(before);
        assertEquals(5, edits.get());
        bones.setBones(List.copyOf(bones.getBones()));
        assertEquals(5, edits.get(), "replacing with the same skeleton is not an edit");
        bones.setBonePose("arm", new Vector3f(1, 0, 0), new Vector3f());
        bones.clearPose();
        assertEquals(5, edits.get(), "poses are not edits");
    }

    @Test
    void socketEditsNotifyButLoadingDoesNot() {
        AttachmentStore sockets = new AttachmentStore();
        AtomicInteger edits = new AtomicInteger();
        sockets.addEditListener(edits::incrementAndGet);
        OMOFormat.AttachmentPointEntry grip = new OMOFormat.AttachmentPointEntry("g", "grip_r", null, null,
                0, 0, 0, 0, 0, 0, 1, 1, 1);
        sockets.load(List.of(grip));
        assertEquals(0, edits.get());
        sockets.put(grip);
        sockets.setSelectedAttachmentId("g");
        assertEquals(0, edits.get());
        sockets.put(new OMOFormat.AttachmentPointEntry("g", "grip_r", null, null, 0, 1, 0, 0, 0, 0, 1, 1, 1));
        sockets.remove("g");
        sockets.setPoints(List.of(grip));
        assertEquals(3, edits.get());
    }
}
