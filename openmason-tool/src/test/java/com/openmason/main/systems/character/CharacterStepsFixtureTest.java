package com.openmason.main.systems.character;

import com.openmason.engine.character.CendaCharacter;
import com.openmason.engine.character.CharacterDefinition;
import com.openmason.engine.character.CharacterDefinition.Vec3;
import com.openmason.engine.character.CharacterOverlay;
import com.openmason.engine.character.CharacterProfile;
import com.openmason.engine.rig.RigJoint;
import org.junit.jupiter.api.Test;
import org.junit.jupiter.api.io.TempDir;

import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.Arrays;
import java.util.EnumSet;
import java.util.List;
import java.util.zip.ZipFile;

import static org.junit.jupiter.api.Assertions.assertArrayEquals;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/**
 * The files the C++ editor's Character workspace (cenda/apps/editor, OpenMason #202) is held to: the same steps on
 * SB_Player's base model, saved after each group of them. ctest {@code editor_characters} replays them against
 * {@code cenda/tests/fixtures/editor/characters}, and this test holds those files to the Java document. Recorded with
 * {@code -Dopenmason.characters.record=true}, never from the C++ side.
 */
class CharacterStepsFixtureTest {

    private static final Path FILES = Path.of("../openmason-engine/cenda/tests/fixtures/editor/characters");
    private static final Path PLAYER = Path.of("../test-fixtures/stonebreak/resources/sbe/Mobs/SB_Player.sbe");

    @TempDir
    Path tmp;

    @Test
    void theFilesAreWhatThisEditorWrites() throws Exception {
        assumeTrue(CendaCharacter.isAvailable(), "native character module unavailable: " + CendaCharacter.unavailableReason());
        Path model = tmp.resolve("Models/SB_Player.omo");
        Files.createDirectories(model.getParent());
        try (ZipFile sbe = new ZipFile(PLAYER.toFile())) {
            Files.write(model, sbe.getInputStream(sbe.getEntry("model.omo")).readAllBytes());
        }
        try (CharacterDocument doc = CharacterDocument.fromModel(model)) {
            CharacterDefinition def = doc.definition();
            save(doc, "new");

            doc.edit("auto-map", null, () -> def.autoMap(doc.rig(), doc.profile()));
            save(doc, "mapped");

            doc.edit("mirror", null, () -> def.mirror(doc.rig(), doc.profile(), CharacterProfile.Side.LEFT, CharacterDefinition.MIRROR_ROLES));
            doc.edit("fit", null, () -> def.fitReferencePose(doc.rig(), doc.profile(), "A"));
            save(doc, "a-pose");
            doc.edit("fit", null, () -> def.fitReferencePose(doc.rig(), doc.profile(), "T"));
            String arm = def.roles().get("upper_arm_r");
            String head = def.roles().get("head");
            String hips = def.roles().get("hips");
            doc.edit("rotate", "pose:" + arm, () -> def.setReferenceRotation(arm, new Vec3(10.5f, -20.25f, 80.125f)));
            doc.edit("rotate", "pose:" + head, () -> def.setReferenceRotation(head, new Vec3(0.1f, 12.3f, -4.7f)));
            doc.edit("reset", null, () -> def.removeReferenceRotation(def.roles().get("lower_leg_l")));
            save(doc, "posed");

            for (CharacterDefinition.StandardSocket s : CharacterDefinition.standardSockets()) {
                doc.edit("place", null, () -> def.placeStandardSocket(doc.rig(), s.name()));
            }
            doc.edit("remove", null, () -> def.removeSocket("grip_r"));
            doc.edit("mirror", null, () -> def.mirror(doc.rig(), doc.profile(), CharacterProfile.Side.LEFT, CharacterDefinition.MIRROR_SOCKETS));
            float[] at = restPoint(doc, doc.rig().find(hips));
            doc.edit("add", null, () -> def.setSocket(new CharacterDefinition.Socket("belt", hips, new Vec3(at[0], at[1], at[2]), Vec3.ZERO, Vec3.ONE)));
            doc.edit("turn", "socket:belt", () -> def.setSocket(new CharacterDefinition.Socket("belt", hips,
                    new Vec3(at[0], at[1], at[2]), new Vec3(0, 33.3f, 0), new Vec3(1.1f, 1, 0.9f))));
            save(doc, "sockets");

            measure(doc);
            CharacterDefinition.Metrics m = def.metrics();
            doc.edit("height", "metric:HEIGHT", () -> def.setMetrics(new CharacterDefinition.Metrics(1.85f, m.eyeHeight(), m.width(),
                    m.hipHeight(), EnumSet.of(CharacterDefinition.Metric.HEIGHT))));
            measure(doc);
            doc.edit("goal", null, () -> def.setIkGoal("look", head));
            doc.edit("chain", null, () -> def.setChain(new CharacterDefinition.Chain("torso", hips, hips, "")));
            doc.edit("chain", null, () -> def.setChain(new CharacterDefinition.Chain("torso", hips, head, "look")));
            doc.edit("remove", null, () -> def.removeChain("jaw"));
            doc.edit("rename", "name", () -> def.setName("Hero"));
            doc.edit("lock", null, () -> def.lock(doc.rig(), doc.profile()));
            save(doc, "finished");
        }
    }

    /** Where a joint is in the model at rest. */
    private static float[] restPoint(CharacterDocument doc, int joint) {
        List<RigJoint> joints = doc.rig().joints();
        float[] locals = new float[joints.size() * 9];
        for (int i = 0; i < joints.size(); i++) {
            RigJoint j = joints.get(i);
            float[] local = {j.pos().x(), j.pos().y(), j.pos().z(), j.rotDeg().x(), j.rotDeg().y(), j.rotDeg().z(),
                    j.scale().x(), j.scale().y(), j.scale().z()};
            System.arraycopy(local, 0, locals, i * 9, 9);
        }
        try (CharacterOverlay rest = CharacterOverlay.build(doc.definition(), doc.rig(), null, locals, null, null)) {
            return Arrays.copyOfRange(rest.points(), joint * 3, joint * 3 + 3);
        }
    }

    private static void measure(CharacterDocument doc) {
        float[] lo = doc.boundsMin();
        float[] hi = doc.boundsMax();
        doc.edit("compute metrics", null, () -> doc.definition().setMetrics(doc.definition().computeMetrics(doc.rig(),
                new Vec3(lo[0], lo[1], lo[2]), new Vec3(hi[0], hi[1], hi[2]))));
    }

    private void save(CharacterDocument doc, String step) throws IOException {
        Path file = tmp.resolve("Characters").resolve(step + ".omchar");
        doc.save(file);
        Path expected = FILES.resolve(step + ".omchar");
        if (Boolean.getBoolean("openmason.characters.record")) {
            Files.createDirectories(FILES);
            Files.copy(file, expected, java.nio.file.StandardCopyOption.REPLACE_EXISTING);
        }
        assertArrayEquals(Files.readAllBytes(expected), Files.readAllBytes(file), step);
    }
}
