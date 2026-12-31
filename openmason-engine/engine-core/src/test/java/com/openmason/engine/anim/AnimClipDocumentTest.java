package com.openmason.engine.anim;

import com.openmason.engine.abi.RigAbi;
import com.openmason.engine.anim.AnimClipDocument.Key;
import com.openmason.engine.anim.AnimClipDocument.Notify;
import com.openmason.engine.anim.AnimClipDocument.Track;
import com.openmason.engine.character.CharacterDefinition;
import com.openmason.engine.rig.CendaRig;
import com.openmason.engine.rig.Rig;
import com.openmason.engine.rig.RigJoint;
import com.openmason.engine.testing.ModelInCode;
import org.joml.Vector3f;
import org.junit.jupiter.api.BeforeEach;
import org.junit.jupiter.api.Test;

import java.io.IOException;
import java.nio.file.Path;
import java.util.List;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertThrows;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/** The binding of clip documents; the format and the queries are ctest {@code anim_clip}'s. */
class AnimClipDocumentTest {

    @BeforeEach
    void library() {
        assumeTrue(CendaRig.isAvailable(), CendaRig.unavailableReason());
    }

    @Test
    void whatIsSetIsRead() {
        try (AnimClipDocument doc = ModelInCode.clip(1.5f, true)) {
            Track track = new Track("part-7", "arm", null, true, List.of(
                new Key(0f, new Vector3f(1, 2, 3), new Vector3f(4, 5, 6), new Vector3f(7, 8, 9), RigAbi.CR_EASE_STEP),
                new Key(1f, new Vector3f(), new Vector3f(), new Vector3f(1))));
            assertEquals(0, doc.setTrack(track));
            assertEquals(List.of(track), doc.tracks());
            doc.addNotify(new Notify("late", 1f, 0.5f, null));
            assertEquals(0, doc.addNotify(new Notify("step", 0.25f, 0f, "{\"foot\":\"left\"}")));
            assertEquals(List.of("step", "late"), doc.notifies().stream().map(Notify::name).toList());
            assertEquals(0.5f, doc.notifies().get(1).durationSeconds());
            assertTrue(doc.notifies().getFirst().payloadJson().contains("left"));
            doc.setMask(List.of("arm", "leg"));
            assertEquals(List.of("arm", "leg"), doc.mask());
            assertEquals(1.5f, doc.header().duration());
            assertThrows(IllegalArgumentException.class, () -> doc.addMarker(new AnimClipDocument.SyncMarker("L", Float.NaN)));
        }
    }

    @Test
    void aShippedClipReadsAndNonsenseIsRefused() throws IOException {
        byte[] bytes = ModelInCode.entry(Path.of("../../test-fixtures/stonebreak/resources/sbe/Mobs/SB_Cow.sbe"), ".omanim");
        try (AnimClipDocument clip = AnimClipDocument.read(bytes)) {
            assertTrue(clip.header().duration() > 0 && !clip.tracks().isEmpty() && !clip.name().isEmpty());
        }
        assertThrows(IOException.class, () -> AnimClipDocument.read(new byte[]{1, 2, 3}));
        assertThrows(IOException.class, () -> AnimClipDocument.read(new byte[0]));
    }

    @Test
    void roleTracksBindToACharactersJoints() {
        try (Rig rig = Rig.create(List.of(RigJoint.part("j", "pelvis", -1, true, null, null, null, null)));
             CharacterDefinition character = CharacterDefinition.create(); AnimClipDocument doc = ModelInCode.clip(1f, true)) {
            character.setSkeleton(rig);
            character.setRole("hips", "j");
            List<Key> keys = List.of(new Key(0f, new Vector3f(), new Vector3f(), new Vector3f(1)));
            doc.setTrack(Track.forRole("hips", false, keys));
            doc.setTrack(Track.forRole("tail", false, keys));
            AnimClipDocument.Bound bound = doc.bindRoles(character);
            try (AnimClipDocument clip = bound.clip()) {
                assertEquals(1, bound.droppedTracks());
                assertEquals("j", clip.tracks().getFirst().partId());
            }
        }
    }
}
