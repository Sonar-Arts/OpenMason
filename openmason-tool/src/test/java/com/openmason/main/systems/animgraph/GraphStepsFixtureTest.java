package com.openmason.main.systems.animgraph;

import com.fasterxml.jackson.databind.ObjectMapper;
import com.fasterxml.jackson.databind.node.ArrayNode;
import com.openmason.engine.character.CendaCharacter;
import com.openmason.engine.character.CharacterProfile;
import com.openmason.main.systems.character.CharacterDocument;
import org.junit.jupiter.api.Test;
import org.junit.jupiter.api.io.TempDir;

import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;
import java.util.Enumeration;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.zip.ZipEntry;
import java.util.zip.ZipFile;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertNull;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/**
 * The files the C++ editor's Animation Graph workspace (cenda/apps/editor, OpenMason #203) is held to: a graph made with
 * the operations this editor's canvas and panels sent, saved after each group of them, and what the debugger said while it
 * played on the goblin. ctest {@code editor_graphs} replays them against {@code cenda/tests/fixtures/editor/graphs}, and
 * this test holds those files to the Java session. Recorded with {@code -Dopenmason.graphs.record=true}, never from the
 * C++ side.
 */
class GraphStepsFixtureTest {

    private static final ObjectMapper JSON = new ObjectMapper();
    private static final Path FILES = Path.of("../openmason-engine/cenda/tests/fixtures/editor/graphs");
    private static final Path GOBLIN = Path.of("../test-fixtures/stonebreak/resources/sbe/Mobs/SB_Goblin.sbe");

    @TempDir
    Path tmp;

    @Test
    void theFilesAreWhatThisEditorWrites() throws Exception {
        assumeTrue(CendaCharacter.isAvailable(), "native module unavailable: " + CendaCharacter.unavailableReason());
        goblin();
        try (AnimGraphSession g = AnimGraphSession.create("New graph", "humanoid")) {
            g.setProjectRoot(tmp);
            save(g, "new");

            for (String[] p : new String[][] {{"speed", "float"}, {"turn", "vec2"}, {"grounded", "bool"}, {"mood", "int"}, {"jump", "trigger"},
                    {"aim", "float"}}) {
                op(g, null, "{'op':'param','name':'%s','type':'%s'}", p[0], p[1]);
            }
            for (String s : new String[] {"idle", "walk", "run", "leap", "wave"}) op(g, null, "{'op':'slot','name':'%s'}", s);
            // The canvas's menu, then the inspector.
            add(g, "clip1", "clip", -400.04, 12.36);
            add(g, "clip2", "clip", -400, 140);
            add(g, "clip3", "clip", -400, 268.75);
            add(g, "clip4", "clip", -400, 400);
            add(g, "blend1d1", "blend1d", -100, 60);
            add(g, "stateMachine1", "stateMachine", 180, 60);
            op(g, null, "{'op':'node','id':'clip1','rename':'idle'}");
            op(g, null, "{'op':'node','id':'clip2','rename':'walk'}");
            op(g, null, "{'op':'node','id':'clip3','rename':'run'}");
            op(g, null, "{'op':'node','id':'clip4','rename':'leap'}");
            for (String s : new String[] {"idle", "walk", "run", "leap"}) op(g, "edit:" + s, "{'op':'node','id':'%s','slot':'%s'}", s, s);
            op(g, "edit:run", "{'op':'node','id':'run','rate':1.13}");
            op(g, "edit:run", "{'op':'node','id':'run','rateParam':'aim'}");
            op(g, "edit:walk", "{'op':'node','id':'walk','sync':'feet'}");
            op(g, "edit:run", "{'op':'node','id':'run','sync':'feet'}");
            op(g, "edit:run", "{'op':'node','id':'run','rateParam':null}");
            op(g, "edit:blend1d1", "{'op':'node','id':'blend1d1','param':'speed'}");
            save(g, "nodes");

            // Links, samples dragged, a node dragged.
            for (String s : new String[] {"idle", "walk", "run"}) op(g, null, "{'op':'link','parent':'blend1d1','child':'%s','at':'append'}", s);
            op(g, "sample:1", "{'op':'sample','node':'blend1d1','index':1,'value':1.517}");
            op(g, "sample:2", "{'op':'sample','node':'blend1d1','index':2,'value':4.982}");
            op(g, "move:run", "{'op':'position','node':'run','x':-420.3,'y':301.1}");
            op(g, null, "{'op':'link','parent':'stateMachine1','child':'blend1d1','at':'append'}");
            op(g, null, "{'op':'link','parent':'stateMachine1','child':'leap','at':'append'}");
            op(g, null, "{'op':'unlink','parent':'blend1d1','at':'sample:0'}");
            op(g, null, "{'op':'link','parent':'blend1d1','child':'idle','at':'append'}");
            op(g, "sample:3", "{'op':'sample','node':'blend1d1','index':2,'value':0.0}");
            save(g, "linked");

            // The machine.
            op(g, null, "{'op':'state','machine':'stateMachine1','name':'blend1d1','rename':'ground'}");
            op(g, null, "{'op':'state','machine':'stateMachine1','name':'conduit1','conduit':true,'x':40.0,'y':-90.0}");
            op(g, null, "{'op':'state','machine':'stateMachine1','name':'state1','x':200.0,'y':50.0}");
            op(g, null, "{'op':'state','machine':'stateMachine1','name':'state1','node':'idle'}");
            op(g, "state", "{'op':'position','machine':'stateMachine1','state':'leap','x':150.2,'y':-20.7}");
            op(g, null, "{'op':'transition','machine':'stateMachine1','from':'ground','to':'leap'}");
            op(g, null, "{'op':'transition','machine':'stateMachine1','from':'leap','to':'ground'}");
            op(g, null, "{'op':'transition','machine':'stateMachine1','from':'*','to':'state1'}");
            op(g, "t0", "{'conditions':[{'param':'speed','op':'>','value':0.35},{'param':'jump'}],'op':'transition','machine':'stateMachine1','index':0}");
            op(g, "t0", "{'priority':2,'op':'transition','machine':'stateMachine1','index':0}");
            op(g, "t0", "{'blend':0.125,'op':'transition','machine':'stateMachine1','index':0}");
            op(g, "t1", "{'mode':'crossfade','op':'transition','machine':'stateMachine1','index':1}");
            op(g, "t1", "{'exitTime':1.0,'op':'transition','machine':'stateMachine1','index':1}");
            op(g, "t1", "{'exitTime':0.85,'op':'transition','machine':'stateMachine1','index':1}");
            op(g, "t2", "{'canInterrupt':false,'op':'transition','machine':'stateMachine1','index':2}");
            op(g, "t2", "{'conditions':[{'param':'mood','op':'==','value':3}],'op':'transition','machine':'stateMachine1','index':2}");
            op(g, null, "{'op':'state','machine':'stateMachine1','name':'conduit1','remove':true}");
            save(g, "machine");

            // A layer over it, and a montage slot on top.
            add(g, "clip1", "clip", 180, 300);
            op(g, "edit:clip1", "{'op':'node','id':'clip1','slot':'wave'}");
            add(g, "layer1", "layer", 460, 60);
            op(g, null, "{'op':'link','parent':'layer1','child':'stateMachine1','at':'base'}");
            op(g, null, "{'op':'link','parent':'layer1','child':'clip1','at':'append'}");
            op(g, null, "{'op':'mask','name':'arm','entries':[{'role':'upper_arm_r','weight':0.8,'depth':2},{'joint':'head','branch':false}]}");
            op(g, "edit:layer1", "{'op':'node','id':'layer1','layers':[{'node':'clip1','mask':'arm','weight':0.65,'weightParam':'aim','passthrough':false}]}");
            add(g, "slot1", "slot", 740, 60);
            op(g, "edit:slot1", "{'op':'node','id':'slot1','name':'body'}");
            op(g, null, "{'op':'link','parent':'slot1','child':'layer1','at':'source'}");
            op(g, null, "{'op':'graph','root':'slot1'}");
            op(g, null, "{'op':'param','name':'turn','remove':true}");
            op(g, null, "{'op':'param','name':'aim','rename':'wave'}");
            assertTrue(g.document().valid(), g.document().problems());
            save(g, "finished");
            op(g, null, "{'op':'layout','onlyMissing':false}");
            save(g, "laid-out");

            Map<String, String> clips = new LinkedHashMap<>();
            clips.put("idle", "file:Clips/Idle.omanim");
            clips.put("walk", "file:Clips/Walking.omanim");
            clips.put("run", "file:Clips/Walking.omanim");
            clips.put("leap", "file:Clips/Stab.omanim");
            clips.put("wave", "file:Clips/Smash.omanim");
            g.setPreview("Characters/goblin.omchar", null);
            clips.forEach((slot, clip) -> g.setPreview(null, Map.of(slot, clip)));
            save(g, "preview");
            play(g);
        }
    }

    /** What the debugger says after each stretch, one line each. */
    private void play(AnimGraphSession g) throws IOException {
        assertNull(g.previewProblem());
        ArrayNode out = JSON.createArrayNode();
        g.setParam("speed", 3.25f);
        g.setParam("wave", 0.5f);
        g.restart();
        for (int i = 0; i < 45; i++) g.step(1f / 60f);
        out.add(g.debug());
        g.fireTrigger("jump");
        for (int i = 0; i < 4; i++) g.step(1f / 60f);
        out.add(g.debug());
        for (int i = 0; i < 90; i++) g.step(1f / 60f);
        out.add(g.debug());
        g.setParam("mood", 3);
        for (int i = 0; i < 6; i++) g.step(1f / 30f);
        out.add(g.debug());
        Path file = tmp.resolve("debug.json");
        Files.writeString(file, JSON.writerWithDefaultPrettyPrinter().writeValueAsString(out) + "\n");
        same(file, "debug.json");
    }

    private static void add(AnimGraphSession g, String id, String type, double x, double y) {
        g.apply(String.format(java.util.Locale.ROOT, "[{\"op\":\"node\",\"id\":\"%s\",\"type\":\"%s\"},{\"op\":\"position\",\"node\":\"%s\",\"x\":%.1f,\"y\":%.1f}]",
                id, type, id, x, y), "add " + type, null);
    }

    private static void op(AnimGraphSession g, String mergeKey, String op, Object... names) {
        g.apply("[" + String.format(op, names).replace('\'', '"') + "]", "edit", mergeKey);
    }

    /** The goblin's base model with its roles, and its clips as files. */
    private void goblin() throws IOException {
        Path model = tmp.resolve("Models/goblin.omo");
        Files.createDirectories(model.getParent());
        Files.createDirectories(tmp.resolve("Clips"));
        try (ZipFile sbe = new ZipFile(GOBLIN.toFile())) {
            Enumeration<? extends ZipEntry> all = sbe.entries();
            while (all.hasMoreElements()) {
                ZipEntry e = all.nextElement();
                Path to = e.getName().equals("model.omo") ? model
                        : e.getName().endsWith("clip.omanim") ? tmp.resolve("Clips/" + e.getName().split("/")[1] + ".omanim") : null;
                if (to != null) Files.write(to, sbe.getInputStream(e).readAllBytes());
            }
        }
        try (CharacterDocument c = CharacterDocument.fromModel(model); CharacterProfile humanoid = CharacterProfile.builtin("humanoid")) {
            c.edit("map", null, () -> c.definition().autoMap(c.rig(), humanoid));
            c.save(tmp.resolve("Characters/goblin.omchar"));
        }
    }

    private void save(AnimGraphSession g, String step) throws IOException {
        Path file = tmp.resolve("AnimGraphs").resolve(step + ".omanimgraph");
        Files.createDirectories(file.getParent());
        g.save(file);
        same(file, step + ".omanimgraph");
    }

    private static void same(Path file, String name) throws IOException {
        Path expected = FILES.resolve(name);
        if (Boolean.getBoolean("openmason.graphs.record")) {
            Files.createDirectories(FILES);
            Files.copy(file, expected, StandardCopyOption.REPLACE_EXISTING);
        }
        assertEquals(List.of(Files.readString(expected).split("\n")), List.of(Files.readString(file).split("\n")), name);
    }
}
