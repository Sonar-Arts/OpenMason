package com.openmason.main.systems.particles.fx;

import com.fasterxml.jackson.databind.JsonNode;
import com.fasterxml.jackson.databind.ObjectMapper;
import com.fasterxml.jackson.databind.node.ObjectNode;
import com.openmason.engine.format.omt.OmtDocument;
import com.openmason.engine.rendering.particles.FxEmitter;
import com.openmason.engine.rendering.particles.FxHost;
import com.openmason.engine.rendering.particles.FxInstance;
import com.openmason.engine.rendering.particles.FxParameter;
import com.openmason.engine.rendering.particles.FxPresets;
import com.openmason.engine.rendering.particles.FxSystem;
import com.openmason.engine.rendering.particles.FxWorld;
import com.openmason.engine.rendering.particles.ParticleEffect;
import com.openmason.engine.rendering.particles.ParticleLibrary;
import com.openmason.engine.rendering.particles.ParticleSystem;
import com.openmason.engine.rendering.particles.graph.FxAttribute;
import com.openmason.engine.rendering.particles.graph.FxGraphJson;
import com.openmason.engine.rendering.particles.graph.FxModule;
import com.openmason.engine.rendering.particles.graph.FxModules;
import com.openmason.engine.rendering.particles.graph.FxOp;
import com.openmason.engine.rendering.particles.graph.FxStageKind;
import com.openmason.engine.rendering.particles.graph.FxType;
import com.openmason.engine.rendering.particles.omfx.OmfxCodec;
import com.openmason.engine.rendering.particles.omfx.OmfxDocument;
import com.openmason.engine.rendering.particles.omfx.OmfxMigration;
import org.junit.jupiter.api.Test;
import org.junit.jupiter.api.io.TempDir;

import java.io.ByteArrayInputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayDeque;
import java.util.ArrayList;
import java.util.Deque;
import java.util.LinkedHashMap;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Set;
import java.util.TreeMap;
import java.util.stream.Stream;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

import static org.junit.jupiter.api.Assertions.assertArrayEquals;
import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertFalse;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/**
 * What the C++ editor's Particles workspace (OpenMason #209) is held to: edits of an FX document, one a line, and below each what the
 * document is afterwards ({@code *.steps}); how a preview plays while it is edited ({@code *.play}); and the timeline's answers
 * ({@code timeline.txt}). ctest {@code editor_fx} replays {@code cenda/tests/fixtures/editor/fx}, and this test holds those files to the
 * Java classes. Record the answers with {@code -Dopenmason.fx.record=true}, never from the C++ side: the steps and questions stay as they
 * are in the files.
 *
 * <p>An answer is the digest of the archive's entries, "*" for unsaved, "u" and "r" for what can be undone and redone, the module that is
 * open in the graph with the digest of its draft, why that is not applied, and then what the edit returned ("->") or why it was refused ("!").
 *
 * <p>The preview's part that needs no GL is here as {@link Preview}: the workspace's {@code FxPreview} went with the workspace.
 */
class FxStepsFixtureTest {

    private static final Path FILES = Path.of(System.getProperty("openmason.fx.dir", "../openmason-engine/cenda/tests/fixtures/editor/fx"));
    private static final boolean RECORD = Boolean.getBoolean("openmason.fx.record");
    private static final ObjectMapper JSON = new ObjectMapper();

    @TempDir
    Path tmp;

    private static List<Path> files(String ending) throws IOException {
        try (Stream<Path> files = Files.list(FILES)) {
            List<Path> out = files.filter(f -> f.toString().endsWith(ending)).sorted().toList();
            assertFalse(out.isEmpty(), ending);
            return out;
        }
    }

    @Test
    void theDocumentsAreWhatThisEditorMakes() throws Exception {
        assumeTrue(OmtDocument.isAvailable(), "the native library is unavailable");
        for (Path script : files(".steps")) {
            Editor editor = new Editor();
            answer(script, line -> editor.answer(line));
        }
    }

    @Test
    void theyPlayAsInThisEditorsPreview() throws Exception {
        assumeTrue(OmtDocument.isAvailable(), "the native library is unavailable");
        for (Path script : files(".play")) {
            Editor editor = new Editor();
            editor.preview = new Preview();
            answer(script, line -> editor.answer(line));
        }
    }

    @Test
    void theTimelineIsWhatThisEditorAnswers() throws Exception {
        assumeTrue(OmtDocument.isAvailable(), "the native library is unavailable");
        answer(FILES.resolve("timeline.txt"), FxStepsFixtureTest::timeline);
    }

    @FunctionalInterface
    private interface Answer {
        String to(String line) throws Exception;
    }

    private static void answer(Path file, Answer answer) throws Exception {
        List<String> told = new ArrayList<>(), lines = Files.readAllLines(file);
        for (int i = 0; i < lines.size(); i++) {
            String line = lines.get(i);
            if (line.startsWith("= ")) continue; // what an earlier run told
            told.add(line);
            if (line.isBlank() || line.startsWith("#")) continue;
            String where = file.getFileName() + ":" + (i + 1) + ": " + line, now;
            try {
                now = "= " + answer.to(line);
            } catch (Exception | AssertionError e) {
                throw new AssertionError(where, e);
            }
            if (!RECORD) assertEquals(i + 1 < lines.size() ? lines.get(i + 1) : "", now, where);
            told.add(now);
        }
        if (RECORD) Files.writeString(file, String.join("\n", told) + "\n");
    }

    // ── Words ────────────────────────────────────────────────────────────

    /** Parts between blanks; "..." is a JSON text, and blanks inside of that or of brackets do not count. */
    private static List<String> words(String line) throws IOException {
        List<String> out = new ArrayList<>();
        StringBuilder word = new StringBuilder();
        boolean quoted = false;
        int depth = 0;
        for (int i = 0; i <= line.length(); i++) {
            char c = i < line.length() ? line.charAt(i) : ' ';
            if (c == ' ' && (!quoted && depth == 0)) {
                if (!word.isEmpty()) out.add(word.charAt(0) == '"' ? JSON.readTree(word.toString()).asText() : word.toString());
                word.setLength(0);
                continue;
            }
            word.append(c);
            if (quoted && c == '\\') word.append(line.charAt(++i));
            else if (c == '"') quoted = !quoted;
            else if (!quoted && (c == '[' || c == '{')) depth++;
            else if (!quoted && (c == ']' || c == '}')) depth--;
        }
        return out;
    }

    private static JsonNode json(String s) throws IOException {
        return JSON.readTree(s);
    }

    private static int i(String s) {
        return Integer.parseInt(s);
    }

    private static float f(String s) {
        return Float.parseFloat(s);
    }

    private static boolean on(String s) {
        return s.equals("1");
    }

    private static int rgba(String s) {
        return (int) Long.parseLong(s.substring(1), 16);
    }

    private static <E extends Enum<E>> E pick(Class<E> type, String name) {
        return Enum.valueOf(type, name.toUpperCase(Locale.ROOT));
    }

    private static List<Float> floats(JsonNode list) {
        List<Float> out = new ArrayList<>();
        list.forEach(v -> out.add(v.floatValue()));
        return out;
    }

    /** FNV-1a. */
    private static final class Digest {
        private long hash = 0xcbf29ce484222325L;

        Digest bytes(byte[] b) {
            for (byte v : b) hash = (hash ^ (v & 0xFF)) * 0x100000001b3L;
            return this;
        }

        Digest text(String s) {
            return bytes(s.getBytes(StandardCharsets.UTF_8));
        }

        Digest number(float v) {
            int bits = Float.floatToRawIntBits(v);
            return bytes(new byte[]{(byte) bits, (byte) (bits >> 8), (byte) (bits >> 16), (byte) (bits >> 24)});
        }

        @Override
        public String toString() {
            return String.format(Locale.ROOT, "%016x", hash);
        }
    }

    private static String bits(double v) {
        return String.format(Locale.ROOT, "%016x", Double.doubleToRawLongBits(v));
    }

    // ── The document ─────────────────────────────────────────────────────

    private final class Editor {
        FxEditorDocument doc;
        Preview preview;
        final Set<String> muted = new LinkedHashSet<>(), soloed = new LinkedHashSet<>();

        String answer(String line) throws Exception {
            String told;
            try {
                String made = step(words(line));
                told = made == null ? "" : " -> " + made;
            } catch (IllegalArgumentException | IllegalStateException | IOException e) {
                told = " ! " + e.getMessage();
            }
            return (preview != null ? preview.state() : state()) + told;
        }

        String state() throws IOException {
            Digest d = new Digest();
            try (ZipInputStream zip = new ZipInputStream(new ByteArrayInputStream(OmfxCodec.write(doc.document())))) {
                for (ZipEntry e; (e = zip.getNextEntry()) != null; ) d.text(e.getName()).bytes(new byte[1]).bytes(zip.readAllBytes());
            }
            StringBuilder out = new StringBuilder(d.toString()).append(' ').append(doc.isDirty() ? "*" : "").append(doc.canUndo() ? "u" : "")
                    .append(doc.canRedo() ? "r" : "").append('.');
            FxEditorDocument.ModuleRef at = doc.draftRef();
            if (at != null) {
                Digest g = new Digest().text(doc.draft().name());
                for (FxGraphDraft.DraftNode n : doc.draft().nodes()) {
                    g.text("\n" + n.id() + "|" + n.op().id() + "|" + String.join(",", n.inputs()) + "|" + (n.attribute() == null ? "~" : n.attribute()) + "|");
                    n.values().forEach(g::number);
                    g.number(n.x()).number(n.y());
                }
                out.append(" [").append(at.effect()).append('/').append(at.stage().name().toLowerCase(Locale.ROOT)).append('/').append(at.index()).append(' ')
                        .append(doc.draft().nodes().size()).append(' ').append(g).append(']');
            }
            new TreeMap<>(doc.draftProblems()).forEach((node, why) -> out.append(" {").append(node).append(": ").append(why).append('}'));
            return out.toString();
        }

        private void show(FxEditorDocument next) {
            doc = next;
            muted.clear();
            soloed.clear();
            if (preview != null) { // as ParticleEditorWorkspace.restartPreview
                preview.show(system());
                preview.restart();
            }
        }

        FxSystem system() {
            return FxTimeline.filter(doc.system(), muted, soloed);
        }

        private Path file(String name) {
            return Files.exists(tmp.resolve(name)) ? tmp.resolve(name) : FILES.resolve(name);
        }

        private String key(String s) {
            return s.equals("-") ? null : s;
        }

        /** What the panels only offer when it is there. */
        private int module(String effect, FxStageKind stage, String index) {
            if (i(index) < 0 || i(index) >= doc.stack(effect, stage).size()) throw new IllegalArgumentException("(no such module)");
            return i(index);
        }

        private int entry(String section, String index) {
            if (i(index) < 0 || i(index) >= doc.view().get(section).size()) throw new IllegalArgumentException("(no such entry)");
            return i(index);
        }

        private String step(List<String> s) throws Exception {
            FxStageKind stage = s.size() > 2 && Set.of("addmodule", "removemodule", "movemodule", "graph").contains(s.get(0))
                    ? pick(FxStageKind.class, s.get(2)) : null;
            switch (s.get(0)) {
                case "new" -> show(FxEditorDocument.create(s.get(1)));
                case "open" -> show(FxEditorDocument.open(file(s.get(1))));
                case "migrate" -> {
                    OmfxMigration.Result r = FxEditorDocument.migrate(file(s.get(1)));
                    show(FxEditorDocument.of(r.document(s.get(2)), null));
                    return String.join(", ", r.documents().stream().map(OmfxDocument::id).toList()) + "; " + String.join("; ", r.warnings());
                }
                case "save" -> {
                    doc.save(tmp.resolve(s.get(1)));
                    if (RECORD) Files.copy(tmp.resolve(s.get(1)), FILES.resolve(s.get(1)), java.nio.file.StandardCopyOption.REPLACE_EXISTING);
                    else assertArrayEquals(Files.readAllBytes(FILES.resolve(s.get(1))), Files.readAllBytes(tmp.resolve(s.get(1))));
                }
                case "seal" -> doc.seal();
                case "undo" -> doc.undo();
                case "redo" -> doc.redo();

                case "addemitter" -> { return doc.addEmitter(s.get(1)); }
                case "dupemitter" -> { return doc.duplicateEmitter(s.get(1)); }
                case "removeemitter" -> { return "" + doc.removeEmitter(s.get(1)); }
                case "renameemitter" -> doc.renameEmitter(s.get(1), s.get(2));
                case "moveemitter" -> doc.moveEmitter(s.get(1), i(s.get(2)));
                case "emitterfield" -> doc.setEmitterField(s.get(1), s.get(2), json(s.get(3)));
                case "playing" -> { return doc.emittersPlaying(s.get(1)).toString(); }

                case "effect" -> {
                    ParticleEffect e = doc.effect(s.get(2));
                    if (e == null) throw new IllegalArgumentException("(no such effect)");
                    ParticleEffect.Builder b = e.toBuilder();
                    for (List<String> part : parts(s, 3)) field(b, part);
                    doc.putEffect(key(s.get(1)), s.get(2), b.build());
                }
                case "addmodule" -> doc.addModule(s.get(1), stage, made(s.subList(4, s.size())), i(s.get(3)));
                case "removemodule" -> doc.removeModule(s.get(1), stage, module(s.get(1), stage, s.get(3)));
                case "movemodule" -> doc.moveModule(s.get(1), stage, module(s.get(1), stage, s.get(3)), i(s.get(4)));
                case "attributes" -> {
                    List<FxAttribute> all = new ArrayList<>();
                    for (JsonNode a : json(s.get(2))) all.add(new FxAttribute(a.get(0).asText(), pick(FxType.class, a.get(1).asText()), floats(a.get(2))));
                    doc.setAttributes(s.get(1), all);
                }

                case "param" -> {
                    List<Float> v = floats(json(s.get(5)));
                    doc.putParameter(key(s.get(1)), key(s.get(2)), new FxParameter(s.get(3), pick(FxParameter.Type.class, s.get(4)), v.get(0), v.get(1), v.get(2), v.get(3)));
                }
                case "removeparam" -> { return "" + doc.removeParameter(s.get(1)); }
                case "entry" -> doc.addEntry(s.get(1), (ObjectNode) json(s.get(2)));
                case "removeentry" -> doc.removeEntry(s.get(1), entry(s.get(1), s.get(2)));
                case "entryfield" -> doc.setEntryField(s.get(1), entry(s.get(1), s.get(2)), s.get(3), json(s.get(4)));
                case "light" -> doc.setLight(key(s.get(1)), s.get(2).equals("null") ? null : json(s.get(2)));
                case "sprite" -> doc.embedSprite(s.get(1), Files.readAllBytes(file(s.get(2))));
                case "removesprite" -> doc.removeSprite(s.get(1));
                case "users" -> { return doc.spriteUsers(s.get(1)) + " " + doc.document().externalTextures(); }

                case "graph" -> doc.openGraph(new FxEditorDocument.ModuleRef(s.get(1), stage, module(s.get(1), stage, s.get(3))));
                case "closegraph" -> doc.openGraph(null);
                case "g" -> {
                    List<List<String>> parts = parts(s, 2);
                    doc.editGraph(key(s.get(1)), g -> {
                        for (List<String> part : parts) g = draft(g, part);
                        return g;
                    });
                }

                // The preview
                case "mute" -> { if (on(s.get(2))) muted.add(s.get(1)); else muted.remove(s.get(1)); }
                case "solo" -> { if (on(s.get(2))) soloed.add(s.get(1)); else soloed.remove(s.get(1)); }
                case "step" -> {
                    for (int n = 0; n < i(s.get(2)); n++) {
                        preview.show(system()); // twice a frame: before the picture, and after the panels
                        preview.step(f(s.get(1)));
                        preview.show(system());
                    }
                }
                case "set" -> {
                    List<Float> v = floats(json(s.get(2)));
                    preview.setParam(s.get(1), v.get(0), v.get(1), v.get(2), v.get(3));
                }
                case "resetparams" -> preview.resetParams();
                case "raise" -> { return "" + (preview.instance != null && preview.instance.raise(s.get(1))); }
                case "restart" -> preview.restart();
                case "floor" -> { preview.floor = on(s.get(1)); preview.restart(); }
                case "loop" -> preview.loop = on(s.get(1));
                case "playing?" -> preview.playing = on(s.get(1));
                case "speed" -> preview.timeScale = f(s.get(1));
                case "wind" -> preview.wind = f(s.get(1));
                default -> throw new AssertionError("what is " + s.get(0));
            }
            return null;
        }
    }

    /** The words from {@code from} on, taken apart at ";". */
    private static List<List<String>> parts(List<String> s, int from) {
        List<List<String>> out = new ArrayList<>(List.of(new ArrayList<>()));
        for (String w : s.subList(from, s.size())) {
            if (w.equals(";")) out.add(new ArrayList<>());
            else out.getLast().add(w);
        }
        return out;
    }

    private static FxModule made(List<String> s) throws IOException {
        return switch (s.get(0)) {
            case "curl" -> FxModules.curlNoiseVelocity(f(s.get(1)), f(s.get(2)), f(s.get(3)));
            case "attractor" -> FxModules.attractor(f(s.get(1)), f(s.get(2)), f(s.get(3)), f(s.get(4)));
            case "pulse" -> FxModules.pulsingRate(f(s.get(1)));
            case "builtin" -> FxModule.builtin(s.get(1));
            case "empty" -> FxGraphDraft.empty(s.get(1)).lower().module();
            default -> FxGraphJson.read("{\"format\":\"openmason.fxgraph\",\"version\":1,\"attributes\":[],\"stages\":[{\"stage\":\"particle_update\",\"modules\":["
                    + s.get(0) + "]}]}").stack(FxStageKind.PARTICLE_UPDATE).get(0);
        };
    }

    private static FxGraphDraft draft(FxGraphDraft g, List<String> s) {
        return switch (s.get(0)) {
            case "add" -> g.addNode(FxOp.of(s.get(1)), f(s.get(2)), f(s.get(3)));
            case "remove" -> g.removeNode(s.get(1));
            case "link" -> g.connect(s.get(1), s.get(2), i(s.get(3)));
            case "unlink" -> g.disconnect(s.get(1), i(s.get(2)));
            case "move" -> g.move(s.get(1), f(s.get(2)), f(s.get(3)));
            case "values" -> {
                try {
                    yield g.setValues(s.get(1), floats(json(s.get(2))));
                } catch (IOException e) {
                    throw new AssertionError(e);
                }
            }
            case "attribute" -> g.setAttribute(s.get(1), s.get(2));
            case "op" -> g.setOp(s.get(1), FxOp.of(s.get(2)));
            case "rename" -> g.rename(s.get(1), s.get(2));
            default -> throw new AssertionError("what is " + s.get(0));
        };
    }

    private static void field(ParticleEffect.Builder b, List<String> s) throws IOException {
        String a = s.get(1), z = s.size() > 2 ? s.get(2) : null;
        switch (s.get(0)) {
            case "name" -> b.name(a);
            case "lifetime" -> b.lifetime(f(a), f(z));
            case "rate" -> b.rate(f(a));
            case "shape" -> b.shape(pick(ParticleEffect.EmitterShape.class, a), f(z), f(s.get(3)), f(s.get(4)), f(s.get(5)));
            case "speed" -> b.speed(f(a), f(z));
            case "direction" -> b.direction(f(a), f(z), f(s.get(3)));
            case "spread" -> b.spread(f(a));
            case "gravity" -> b.gravity(f(a), f(z), f(s.get(3)));
            case "drag" -> b.drag(f(a));
            case "wind" -> b.wind(f(a));
            case "startSize" -> b.startSize(f(a), f(z));
            case "endSize" -> b.endSize(f(a), f(z));
            case "sizeKeys" -> {
                List<ParticleEffect.SizeKey> keys = new ArrayList<>();
                for (JsonNode k : json(a)) keys.add(new ParticleEffect.SizeKey(k.get(0).floatValue(), k.get(1).floatValue()));
                b.sizeKeys(keys);
            }
            case "colors" -> b.colors(rgba(a), rgba(z));
            case "colorKeys" -> {
                List<ParticleEffect.ColorKey> keys = new ArrayList<>();
                for (JsonNode k : json(a)) keys.add(new ParticleEffect.ColorKey(k.get(0).floatValue(), rgba(k.get(1).asText())));
                b.colorKeys(keys);
            }
            case "colorJitter" -> b.colorJitter(f(a));
            case "fade" -> b.fade(f(a), f(z));
            case "additive" -> b.additive(f(a));
            case "emissive" -> b.emissive(on(a));
            case "softness" -> b.softness(f(a));
            case "orientation" -> b.orientation(pick(ParticleEffect.Orientation.class, a));
            case "stretch" -> b.stretch(f(a));
            case "rotation" -> b.rotation(f(a), f(z));
            case "spin" -> b.spin(f(a), f(z));
            case "sprite" -> b.sprite(pick(ParticleEffect.Sprite.class, a));
            case "textures" -> {
                List<String> names = new ArrayList<>();
                json(a).forEach(n -> names.add(n.asText()));
                b.textureNames(names);
            }
            case "animate" -> b.animateFrames(on(a));
            case "collides" -> b.collides(f(z), f(s.get(3))).collides(on(a));
            case "subEmitters" -> {
                List<ParticleEffect.SubEmitter> subs = new ArrayList<>();
                for (JsonNode x : json(a)) {
                    subs.add(new ParticleEffect.SubEmitter(named(x.get(0).asText()), pick(ParticleEffect.Trigger.class, x.get(1).asText()), x.get(2).asInt(),
                            x.get(3).floatValue(), x.get(4).floatValue()));
                }
                b.subEmitters(subs);
            }
            case "maxLive" -> b.maxLive(i(a));
            case "priority" -> b.priority(pick(ParticleEffect.Priority.class, a));
            case "lodDistance" -> b.lodDistance(f(a));
            case "simulation" -> b.simulation(pick(ParticleEffect.Simulation.class, a));
            default -> throw new AssertionError("what is " + s.get(0));
        }
    }

    /** Something to spawn: only its name gets into the document. */
    private static ParticleEffect named(String name) {
        return ParticleEffect.builder(name).build();
    }

    // ── The preview ──────────────────────────────────────────────────────

    /** The simulation of the workspace's preview, without its picture: 60000 particles over a floor, seen from one place. */
    private static final class Preview {
        private static final float REPLAY_PAUSE = 0.6f;

        private ParticleSystem particles;
        private FxWorld world;
        FxInstance instance;
        private FxSystem shown;
        private float replayIn = -1f;
        private final Map<String, float[]> params = new LinkedHashMap<>();
        private final Deque<String> log = new ArrayDeque<>();
        boolean playing = true, loop = true, floor = true;
        float timeScale = 1f, wind;

        Preview() {
            rebuildWorld();
        }

        private void rebuildWorld() {
            if (world != null) world.close();
            particles = new ParticleSystem(60_000);
            particles.disableGpu(); // there is no context
            particles.setCollider((x, y, z) -> floor && y < 0);
            world = new FxWorld(particles);
            world.setHost(new FxHost() {
                @Override
                public void event(FxInstance inst, String name, double x, double y, double z) {
                    note(String.format(Locale.ROOT, "%.2fs event %s", inst.time(), name));
                }

                @Override
                public void sound(FxInstance inst, String sound, double x, double y, double z, float volume) {
                    note(String.format(Locale.ROOT, "%.2fs sound %s", inst.time(), sound));
                }
            });
            instance = null;
        }

        private void note(String line) {
            log.addFirst(line);
            while (log.size() > 12) log.removeLast();
        }

        void show(FxSystem next) {
            if (next == shown && instance != null) return;
            if (instance == null || shown == null) {
                shown = next;
                start();
                return;
            }
            if (!next.name().equals(shown.name())) {
                shown = next;
                restart();
                return;
            }
            for (FxHotSwap.Swap s : FxHotSwap.plan(shown, next)) particles.replace(s.old(), s.updated());
            instance.retarget(next);
            shown = next;
            applyParams();
        }

        void restart() {
            rebuildWorld();
            start();
        }

        private void start() {
            replayIn = -1f;
            if (shown == null) return;
            instance = world.play(shown, 0, 0.05f, 0);
            applyParams();
        }

        void setParam(String name, float... values) {
            params.put(name, values.clone());
            applyParams();
        }

        void resetParams() {
            params.clear();
            restart();
        }

        private void applyParams() {
            if (instance == null || shown == null) return;
            for (FxParameter p : shown.parameters()) {
                float[] v = params.get(p.name());
                if (v == null) continue;
                switch (p.type()) {
                    case FLOAT -> instance.setParam(p.name(), v[0]);
                    case VECTOR -> instance.setParam(p.name(), v[0], v[1], v[2]);
                    case COLOR -> instance.setParamColor(p.name(), channel(v[0]) << 24 | channel(v[1]) << 16 | channel(v[2]) << 8 | channel(v[3]));
                }
            }
        }

        private static int channel(float v) {
            return Math.round(Math.max(0f, Math.min(1f, v)) * 255f);
        }

        void step(float dt) {
            if (playing && shown != null) {
                float scaled = Math.min(dt * timeScale, ParticleSystem.MAX_STEP);
                particles.setWind(wind, 0f, 0f);
                if (instance != null && instance.isAlive()) {
                    world.update(scaled);
                } else if (loop) {
                    if (replayIn < 0f) replayIn = REPLAY_PAUSE;
                    replayIn -= scaled;
                    world.update(scaled);
                    if (replayIn <= 0f) {
                        if (instance != null) instance.release();
                        start();
                    }
                } else {
                    world.update(scaled);
                }
            }
            particles.setViewer(3, 2, 5); // as every picture does, after the step
        }

        String state() {
            int n = particles.liveCount();
            Digest d = new Digest();
            for (int i = 0; i < n; i++) d.number((float) particles.worldX(i)).number((float) particles.worldY(i)).number((float) particles.worldZ(i));
            return bits(instance == null ? 0 : instance.time()) + " live " + n + " dropped " + particles.droppedTotal() + " at " + d + " " + log;
        }
    }

    // ── The timeline ─────────────────────────────────────────────────────

    private static String timeline(String line) throws IOException {
        List<String> s = words(line);
        return switch (s.get(0)) {
            case "cycles" -> { // delay duration interval loops burst horizon
                StringBuilder out = new StringBuilder();
                List<FxTimeline.Cycle> all = FxTimeline.cycles(emitter("e", s.subList(1, 6)), Double.parseDouble(s.get(6)));
                Digest d = new Digest();
                for (FxTimeline.Cycle c : all) d.text(c.index() + " " + bits(c.start()) + " " + bits(c.end()) + " " + c.burst() + "\n");
                if (!all.isEmpty()) out.append(' ').append(bits(all.getLast().start())).append(' ').append(bits(all.getLast().end()));
                yield all.size() + " " + d + out;
            }
            case "length" -> {
                FxSystem.Builder b = FxSystem.builder("s");
                List<List<String>> parts = parts(s, 1);
                for (int i = 0; i < parts.size(); i++) b.emitter(emitter("e" + i, parts.get(i)));
                yield bits(FxTimeline.length(b.build()));
            }
            case "filter" -> { // preset muted soloed
                FxSystem of = FxPresets.ALL.stream().filter(p -> p.name().equals(s.get(1))).findFirst().orElseThrow();
                StringBuilder out = new StringBuilder();
                for (FxEmitter e : FxTimeline.filter(of, names(s.get(2)), names(s.get(3))).emitters()) {
                    out.append(e.name()).append(' ').append(e.burst()).append(' ').append(bits(e.rateScale())).append(' ').append(bits(e.delay())).append("; ");
                }
                yield out.toString().strip();
            }
            case "presets" -> String.join(" ", FxEditorDocument.presets());
            default -> throw new AssertionError(line);
        };
    }

    private static List<String> names(String list) throws IOException {
        List<String> out = new ArrayList<>();
        json(list).forEach(n -> out.add(n.asText()));
        return out;
    }

    private static FxEmitter emitter(String name, List<String> s) {
        return FxEmitter.builder(name, ParticleLibrary.Presets.SPARKS).delay(f(s.get(0))).duration(s.get(1).equals("forever") ? FxEmitter.FOREVER : f(s.get(1)))
                .interval(f(s.get(2))).loops(i(s.get(3))).burst(i(s.get(4))).build();
    }
}
