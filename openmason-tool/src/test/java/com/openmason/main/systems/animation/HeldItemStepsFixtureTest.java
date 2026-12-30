package com.openmason.main.systems.animation;

import com.fasterxml.jackson.databind.JsonNode;
import com.fasterxml.jackson.databind.ObjectMapper;
import com.fasterxml.jackson.databind.node.ArrayNode;
import com.fasterxml.jackson.databind.node.ObjectNode;
import com.openmason.api.viewport.HeldItemProvider;
import com.openmason.engine.character.CendaCharacter;
import com.openmason.engine.character.CharacterProfile;
import com.openmason.engine.rig.JointPalette;
import com.openmason.main.systems.character.CharacterDocument;
import org.joml.Matrix4f;
import org.joml.Matrix4fc;
import org.junit.jupiter.api.Test;
import org.junit.jupiter.api.io.TempDir;

import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.List;
import java.util.zip.ZipFile;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertNull;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/**
 * Where the previews of this editor put a game's items in SB_Player's hands, as {@link AnimationViewport} asks for them: in the
 * pose of a clip, and in the pose the Eyes view draws. The C++ editor (OpenMason #214) is held to the same numbers by ctest
 * {@code editor_animations}. The items are Stonebreak's: {@code held_items/java.json}, recorded there by
 * {@code StonebreakManifestTest}. Recorded with {@code -Dopenmason.held.record=true}, never from the C++ side.
 */
class HeldItemStepsFixtureTest {

    private static final ObjectMapper JSON = new ObjectMapper();
    private static final Path FILES = Path.of("../openmason-engine/cenda/tests/fixtures/editor/held_items");
    private static final Path PLAYER = Path.of("../test-fixtures/stonebreak/resources/sbe/Mobs/SB_Player.sbe");
    /** Time, yaw and pitch of the eyes, their field of view; no more than the time: not from the eyes. */
    private static final float[][] VIEWS = {{0f}, {0.3f}, {0f, 0f, 0f, 70f}, {0.3f, 35f, -20f, 50f}};

    @TempDir
    Path tmp;

    /** The game's items; what it is to draw goes into {@code drawn}. */
    private record Items(JsonNode all, List<Matrix4f> drawn) implements HeldItemProvider {
        @Override public String id() { return "game"; }
        @Override public String label() { return "Items"; }
        @Override public List<Item> items() { return List.of(); }
        @Override public Mount mount(String itemId) {
            float[] m = new float[16];
            for (int i = 0; i < 16; i++) m[i] = all.path(itemId).path("offset").path(i).floatValue();
            return new Mount(all.path(itemId).path("socket").asText(), new Matrix4f().set(m));
        }
        @Override public void render(String itemId, Matrix4fc model, Matrix4fc view, Matrix4fc projection) {
            drawn.add(new Matrix4f(model));
        }
    }

    @Test
    void theItemsAreWhereThisEditorPutsThem() throws IOException {
        assumeTrue(CendaCharacter.isAvailable(), "native module unavailable: " + CendaCharacter.unavailableReason());
        Items items = new Items(JSON.readTree(FILES.resolve("java.json").toFile()), new ArrayList<>());
        ArrayNode places = JSON.createArrayNode();
        Path clip = tmp.resolve("strike.omanim");
        try (AnimationSession doc = AnimationSession.open(clip, player(clip), tmp);
             HeldItemPreview held = new HeldItemPreview(() -> List.of(items)); EyesView eyes = new EyesView()) {
            for (float[] v : VIEWS) {
                doc.setTime(v[0]);
                JointPalette palette = doc.poseAt(v[0]);
                if (v.length > 1) {
                    eyes.setLook(v[1], v[2]);
                    eyes.setFov(v[3]);
                    assertTrue(eyes.update(doc.model().rig(), doc.model().definition(), palette, doc.baseMatrix(v[0]), doc::poseWith, 900, 600), eyes.problem());
                    palette = eyes.palette();
                }
                ObjectNode at = places.addObject();
                ArrayNode view = at.putArray("view");
                for (float f : v) view.add(f);
                ObjectNode of = at.putObject("items");
                for (var names = items.all.fieldNames(); names.hasNext(); ) {
                    String id = names.next();
                    items.drawn.clear();
                    held.select("game:" + id);
                    held.draw(doc.model().geometry(), doc.model().definition(), palette, eyes.view(), eyes.projection());
                    assertNull(held.problem(), id);
                    ArrayNode matrix = of.putArray(id);
                    for (float f : items.drawn.getFirst().get(new float[16])) matrix.add(f);
                }
            }
        }
        Path file = FILES.resolve("places.json");
        if (Boolean.getBoolean("openmason.held.record")) Files.writeString(file, JSON.writeValueAsString(places) + "\n");
        JsonNode recorded = JSON.readTree(file.toFile()), now = JSON.readTree(JSON.writeValueAsString(places));
        assertEquals(recorded.size(), now.size());
        for (int i = 0; i < now.size(); i++) {
            assertEquals(recorded.get(i).path("view"), now.get(i).path("view"));
            for (var e : recorded.get(i).path("items").properties()) {
                JsonNode is = now.get(i).path("items").path(e.getKey());
                for (int k = 0; k < 16; k++) assertEquals(e.getValue().get(k).floatValue(), is.path(k).floatValue(), 1e-5f, e.getKey());
            }
        }
    }

    /** SB_Player with its roles, its hands' sockets and its eyes; one of its clips goes to {@code clip}. */
    private Path player(Path clip) throws IOException {
        Path model = tmp.resolve("Models/player.omo"), file = tmp.resolve("Characters/player.omchar");
        Files.createDirectories(model.getParent());
        try (ZipFile sbe = new ZipFile(PLAYER.toFile())) {
            Files.write(model, sbe.getInputStream(sbe.getEntry("model.omo")).readAllBytes());
            Files.write(clip, sbe.getInputStream(sbe.getEntry("states/strike/clip.omanim")).readAllBytes());
        }
        try (CharacterDocument c = CharacterDocument.fromModel(model); CharacterProfile humanoid = CharacterProfile.builtin("humanoid")) {
            c.edit("map", null, () -> c.definition().autoMap(c.rig(), humanoid));
            for (String socket : List.of("grip_r", "grip_l", "eyes")) {
                c.edit("place", null, () -> c.definition().placeStandardSocket(c.rig(), socket));
            }
            c.save(file);
        }
        return file;
    }
}
