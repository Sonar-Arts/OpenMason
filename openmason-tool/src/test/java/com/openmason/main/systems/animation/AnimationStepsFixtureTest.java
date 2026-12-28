package com.openmason.main.systems.animation;

import com.fasterxml.jackson.databind.JsonNode;
import com.fasterxml.jackson.databind.ObjectMapper;
import com.fasterxml.jackson.databind.node.ArrayNode;
import com.fasterxml.jackson.databind.node.ObjectNode;
import com.openmason.engine.anim.AnimClipDocument;
import com.openmason.engine.anim.AnimationAuthoring;
import com.openmason.engine.character.CendaCharacter;
import com.openmason.engine.character.CharacterProfile;
import com.openmason.engine.character.Retargeter;
import com.openmason.engine.format.omo.CendaImport;
import com.openmason.engine.rig.RigJoint;
import com.openmason.main.systems.character.CharacterDocument;
import com.openmason.main.systems.io.ModelImportService;
import org.junit.jupiter.api.Test;
import org.junit.jupiter.api.io.TempDir;

import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;
import java.util.Arrays;
import java.util.Locale;
import java.util.zip.ZipFile;

import static org.junit.jupiter.api.Assertions.assertArrayEquals;
import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/**
 * The files the C++ editor's Animation workspace (cenda/apps/editor, OpenMason #204) is held to: clips made with the operations
 * this editor's timeline and panels sent, saved after each group of them, and how the last of them poses the goblin. ctest
 * {@code editor_animations} replays them against {@code cenda/tests/fixtures/editor/animations}, and this test holds those files to
 * the Java session. Recorded with {@code -Dopenmason.animations.record=true}, never from the C++ side.
 */
class AnimationStepsFixtureTest {

    private static final ObjectMapper JSON = new ObjectMapper();
    private static final Path FILES = Path.of("../openmason-engine/cenda/tests/fixtures/editor/animations");
    private static final Path MOBS = Path.of("../test-fixtures/stonebreak/resources/sbe/Mobs");
    private static final Path CUBE = Path.of("../openmason-engine/cenda/tests/fixtures/import/morph_cube.gltf");

    @TempDir
    Path tmp;

    private AnimationSession s;

    @Test
    void theFilesAreWhatThisEditorWrites() throws Exception {
        assumeTrue(CendaCharacter.isAvailable(), "native module unavailable: " + CendaCharacter.unavailableReason());
        Path goblin = character("SB_Goblin.sbe", "goblin"), player = character("SB_Player.sbe", "player");
        try (AnimationSession clip = AnimationSession.create(tmp.resolve("Models/goblin.omo"), "New Clip", 30f, 1f)) {
            s = clip;
            save("new");
            keys();
            save("keys");
            layers();
            save("layers");
            controlRig();
            save("rig");
            events();
            save("finished");
            poses();
        }
        try (AnimationSession clip = AnimationSession.open(tmp.resolve("Clips/Walking.omanim"), goblin, tmp)) {
            s = clip;
            op("limp", null, "{'op':'key','layer':'Base','joint':'role:head','time':0.25,'rot':[0,0,12.5]}");
            save("walking");
        }
        try (AnimationSession clip = AnimationSession.create(player, "New Clip", 30f, 1f);
             CharacterDocument source = CharacterDocument.open(goblin, tmp);
             AnimClipDocument walking = AnimClipDocument.read(Files.readAllBytes(tmp.resolve("Clips/Walking.omanim")));
             Retargeter way = Retargeter.create(source.rig(), source.definition(), clip.model().rig(), clip.model().definition())) {
            s = clip;
            clip.authoring().importRetargeted(walking, way, clip.fps(), "Retarget");
            save("retargeted");
        }
        shapeKeys();
    }

    private void keys() {
        key(0, "elbow_l", 0f);
        op("key", "key", "{'op':'key','layer':'Base','joint':'%s','time':0.25,'rot':[0,0,70.5]}", id("elbow_l"));
        op("key", "key", "{'op':'key','layer':'Base','joint':'%s','time':0.25,'rot':[0,0,64.25]}", id("elbow_l"));
        op("key", null, "{'op':'key','layer':'Base','joint':'%s','time':0.5,'easing':'EASE_IN_OUT','pos':[0.01,-0.02,0.03],'rot':[10.5,0,20],'scale':[1,1.1,1]}",
                id("elbow_l"));
        key(0, "wrist_l", 0.25f);
        op("key", null, "{'op':'key','layer':'Base','joint':'%s','time':0.75,'rot':[0,33.3,0]}", id("wrist_l"));
        op("rename", null, "{'op':'header','name':'Wave'}");
        op("duration", "duration", "{'op':'header','duration':1.5}");
        op("move", null, "{'op':'move_keys','layer':'Base','joint':'%s','offset':0.1,'times':[0.25]}", id("elbow_l"));
        op("ease", null, "{'op':'easing','layer':'Base','joint':'%s','easing':'STEP','times':[0.25]}", id("wrist_l"));
        op("delete", null, "{'op':'remove_keys','layer':'Base','joint':'%s','times':[0.75]}", id("wrist_l"));
    }

    private void layers() {
        op("add", null, "{'op':'layer','name':'Arms','mode':'override'}");
        op("mask", null, "{'op':'layer','name':'Arms','mask':[{'joint':'%s','weight':1.0,'branch':true}]}", id("shoulder_l"));
        op("key", null, "{'op':'key','layer':'Arms','joint':'%s','time':0.2,'rot':[0,0,45]}", id("shoulder_l"));
        op("weight", "weight", "{'op':'layer','name':'Arms','weight':0.5}");
        op("add", null, "{'op':'layer','name':'Additive 2','mode':'additive'}");
        op("key", null, "{'op':'key','layer':'Additive 2','joint':'%s','time':0.0,'rot':[15,0,0]}", id("neck"));
        op("mesh space", null, "{'op':'layer','name':'Additive 2','meshSpace':true}");
        for (String k : new String[] {"0.0,'value':0.0", "0.5,'value':1.0", "1.0,'value':0.25"}) {
            op("weight key", null, "{'op':'layer_weight','layer':'Additive 2','time':" + k + "}");
        }
        // Dragged by 0.1 s.
        op("move", null, "{'op':'layer_weight','layer':'Additive 2','time':0.5,'remove':true},{'op':'layer_weight','layer':'Additive 2','time':0.6,'value':1.0}");
        op("delete", null, "{'op':'layer_weight','layer':'Additive 2','time':1.0,'remove':true}");
        op("add", null, "{'op':'layer','name':'Layer 3','mode':'override'}");
        op("passthrough", null, "{'op':'layer','name':'Layer 3','passthrough':false}");
        op("mute", null, "{'op':'layer','name':'Layer 3','mute':true}");
        op("down", null, "{'op':'layer','name':'Layer 3','index':2}");
    }

    private void controlRig() {
        // The chosen joint and the two above it, as the panel took them.
        var joints = s.model().rig().joints();
        RigJoint end = joints.get(s.model().rig().find("wrist_l")), mid = joints.get(end.parent());
        op("limb", null, "{'op':'effector','name':'IK wrist_l','kind':'twoBone','upper':'%s','mid':'%s','end':'%s'}", joints.get(mid.parent()).id(), mid.id(), end.id());
        op("match", null, "{'op':'match','effector':'IK wrist_l','time':0.5,'to':'ik'}");
        op("move", null, "{'op':'effector_key','effector':'IK wrist_l','time':0.9,'weight':1.0,'pos':[0.35,0.6,-0.3]}");
        op("pole", null, "{'op':'effector_key','effector':'IK wrist_l','time':0.9,'pole':[0.6,0.5,0.4]}");
        op("weight", null, "{'op':'effector_key','effector':'IK wrist_l','time':1.2,'weight':0.0,'pos':[0.3,0.55,-0.2]}");
        op("look-at", null, "{'op':'effector','name':'Aim neck','kind':'aim','joints':['%s'],'axis':[0,0,-1]}", id("neck"));
        op("move", null, "{'op':'effector_key','effector':'Aim neck','time':0.3,'weight':1.0,'pos':[0.5,1.25,-2]}");
        // Dragged by 0.2 s, as its keys come from the view.
        op("move", null, "{'op':'effector_key','effector':'Aim neck','time':0.3,'remove':true},{'op':'effector_key','effector':'Aim neck','time':0.5,'pos':[0.5,1.25,-2],'weight':1.0}");
    }

    private void events() {
        op("overlay", null, "{'op':'clip_layer','type':'OVERLAY'}");
        op("fade", "fade", "{'op':'clip_layer','fadeIn':0.2}");
        op("priority", "priority", "{'op':'clip_layer','priority':2}");
        op("mask", null, "{'op':'clip_layer','mask':['%s']}", id("shoulder_l"));
        op("root", null, "{'op':'root_motion','joint':'%s','axes':['x','z','yaw']}", s.model().rig().joints().getFirst().id());
        op("root", null, "{'op':'key','layer':'Base','joint':'%s','time':0.0,'pos':[0,0,0]}", s.model().rig().joints().getFirst().id());
        op("root", null, "{'op':'key','layer':'Base','joint':'%s','time':1.2,'pos':[0.4,0,-1.1],'rot':[0,40,0]}", s.model().rig().joints().getFirst().id());
        op("notify", null, "{'op':'notify','name':'footstep','time':0.25,'payload':{'foot':'left','loud':0.5}}");
        op("notify", null, "{'op':'notify','name':'range','time':0.5,'duration':1.0}");
        op("notify", null, "{'op':'notify','name':'event','time':0.1}");
        op("notify", null, "{'op':'notify','index':0,'remove':true}");
        op("marker", null, "{'op':'marker','name':'foot','time':0.25}");
        op("marker", null, "{'op':'marker','name':'other','time':0.75}");
        op("curve", null, "{'op':'curve','name':'trail','keys':[{'time':0.0,'value':0.0}]}");
        op("curve", null, "{'op':'curve','name':'trail','keys':[{'time':0.0,'value':0.0},{'time':0.4,'value':0.85}]}");
        op("additive", null, "{'op':'additive','reference':'frame','time':0.2}");
        op("additive", null, "{'op':'additive','reference':'character'}");
    }

    /** Where the joints are at some times, with and without the control rig, its handles, and the root's way. */
    private void poses() throws IOException {
        ArrayNode all = JSON.createArrayNode();
        for (float t : new float[] {0f, 0.2f, 0.37f, 0.9f, 1.3f}) {
            ObjectNode at = all.addObject();
            at.put("time", t);
            for (int stage : new int[] {AnimationAuthoring.STAGE_LAYERS, AnimationAuthoring.STAGE_FINAL}) {
                s.setStage(stage);
                s.setTime(t);
                ArrayNode points = at.putArray(stage == AnimationAuthoring.STAGE_LAYERS ? "joints" : "final");
                float[] p = s.overlay().points();
                for (int i = 0; i < s.overlay().jointCount() * 3; i++) points.add(p[i]);
            }
            at.set("handles", JSON.readTree(s.authoring().handles(t)));
            ArrayNode way = at.putArray("way");
            for (float f : s.authoring().rootMotion(t)) way.add(f);
        }
        Path file = tmp.resolve("poses.json");
        Files.writeString(file, JSON.writeValueAsString(all) + "\n");
        record(file, "poses.json");
        assertEquals(JSON.readTree(Files.readString(FILES.resolve("poses.json"))), JSON.readTree(Files.readString(file)));
    }

    private void shapeKeys() throws IOException {
        assumeTrue(CendaImport.isAvailable(), "native importer unavailable");
        Path model = tmp.resolve("Models/cube.omo");
        Files.write(model, ModelImportService.convert(CUBE, CendaImport.Options.defaults()).omo());
        record(model, "cube.omo");
        Files.copy(FILES.resolve("cube.omo"), model, StandardCopyOption.REPLACE_EXISTING);
        try (AnimationSession clip = AnimationSession.create(model, "New Clip", 30f, 1f)) {
            s = clip;
            op("key", null, "{'op':'morph_key','layer':'Base','morph':'Smile','time':0.0,'value':0.0}");
            op("key", null, "{'op':'morph_key','layer':'Base','morph':'Smile','time':0.5,'value':0.75}");
            op("key", null, "{'op':'morph_key','layer':'Base','morph':'Frown','time':0.2,'value':0.4}");
            op("move", null, "{'op':'morph_key','layer':'Base','morph':'Smile','time':0.5,'remove':true},{'op':'morph_key','layer':'Base','morph':'Smile','time':0.7,'value':0.75}");
            save("shapes");
        }
    }

    // ------------------------------------------------------------------------------------------------

    /** "Key (K)": the joint's own value on the layer. */
    private void key(int layer, String joint, float t) {
        float[] v = s.authoring().layerValue(layer, s.model().rig().find(joint), t);
        ObjectNode k = JSON.createObjectNode().put("op", "key").put("layer", "Base").put("joint", id(joint)).put("time", t);
        String[] members = {"pos", "rot", "scale"};
        for (int m = 0; m < 3; m++) {
            ArrayNode a = k.putArray(members[m]);
            for (float f : Arrays.copyOfRange(v, m * 3, m * 3 + 3)) a.add(f);
        }
        s.apply("[" + k + "]", "key", null);
    }

    private String id(String joint) {
        return s.model().rig().joints().get(s.model().rig().find(joint)).id();
    }

    private void op(String label, String mergeKey, String ops, Object... names) {
        s.apply("[" + String.format(Locale.ROOT, ops, names).replace('\'', '"') + "]", label, mergeKey);
    }

    /** A mob's base model, its clips as files, and its roles. */
    private Path character(String mob, String name) throws IOException {
        Path model = tmp.resolve("Models/" + name + ".omo");
        Files.createDirectories(model.getParent());
        Files.createDirectories(tmp.resolve("Clips"));
        try (ZipFile sbe = new ZipFile(MOBS.resolve(mob).toFile())) {
            Files.write(model, sbe.getInputStream(sbe.getEntry("model.omo")).readAllBytes());
            var walking = sbe.getEntry("states/Walking/clip.omanim");
            if (walking != null && name.equals("goblin")) Files.write(tmp.resolve("Clips/Walking.omanim"), sbe.getInputStream(walking).readAllBytes());
        }
        Path file = tmp.resolve("Characters/" + name + ".omchar");
        try (CharacterDocument c = CharacterDocument.fromModel(model); CharacterProfile humanoid = CharacterProfile.builtin("humanoid")) {
            c.edit("map", null, () -> c.definition().autoMap(c.rig(), humanoid));
            c.save(file);
        }
        return file;
    }

    private void save(String step) throws IOException {
        Path file = tmp.resolve("Animations").resolve(step + ".omanim");
        s.save(file);
        record(file, step + ".omanim");
        assertArrayEquals(Files.readAllBytes(FILES.resolve(step + ".omanim")), Files.readAllBytes(file), step);
    }

    private static void record(Path file, String name) throws IOException {
        if (!Boolean.getBoolean("openmason.animations.record")) return;
        Files.createDirectories(FILES);
        Files.copy(file, FILES.resolve(name), StandardCopyOption.REPLACE_EXISTING);
    }
}
