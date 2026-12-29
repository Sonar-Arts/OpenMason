package com.openmason.main.systems.uiEditor;

import com.fasterxml.jackson.databind.JsonNode;
import com.openmason.engine.format.omui.OmuiArchive;
import com.openmason.engine.format.omui.OmuiReader;
import com.openmason.engine.format.omui.OmuiWriter;
import com.openmason.engine.format.omui.UiAnimationClip;
import com.openmason.engine.format.omui.UiBezier;
import com.openmason.engine.format.omui.UiBytes;
import com.openmason.engine.format.omui.UiDependency;
import com.openmason.engine.format.omui.UiDocument;
import com.openmason.engine.format.omui.UiEasing;
import com.openmason.engine.format.omui.UiFormatException;
import com.openmason.engine.format.omui.UiNode;
import com.openmason.engine.format.omui.UiStateMachine;
import com.openmason.engine.format.omui.UiStyleSheet;
import com.openmason.engine.format.omui.UiValue;
import com.openmason.engine.format.omui.ValueType;
import com.openmason.engine.ui.assets.edit.AssetEdit;
import com.openmason.engine.ui.assets.edit.RelinkOperations;
import com.openmason.main.systems.uiEditor.command.AnimationCommands;
import com.openmason.main.systems.uiEditor.command.DocumentCommands;
import com.openmason.main.systems.uiEditor.command.NodeCommands;
import com.openmason.main.systems.uiEditor.command.OverrideCommands;
import com.openmason.main.systems.uiEditor.command.UiClipboard;
import com.openmason.main.systems.uiEditor.command.UiCommand;
import com.openmason.main.systems.uiEditor.command.UiHistory;
import com.openmason.main.systems.uiEditor.document.NodeLocation;
import com.openmason.main.systems.uiEditor.document.Nodes;
import com.openmason.main.systems.uiEditor.document.UiEditorDocument;
import com.openmason.main.systems.uiEditor.document.UiTree;
import com.openmason.main.systems.uiEditor.timeline.ClipEdits;
import com.openmason.main.systems.uiEditor.timeline.ClipEdits.KeyId;
import com.openmason.main.systems.uiEditor.timeline.ClipEdits.TrackId;
import com.openmason.main.systems.uiEditor.timeline.TimelineSession;

import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.function.UnaryOperator;

import static com.openmason.main.systems.uiEditor.UiDocFixtures.d;
import static com.openmason.main.systems.uiEditor.UiDocFixtures.digest;
import static com.openmason.main.systems.uiEditor.UiDocFixtures.i;
import static com.openmason.main.systems.uiEditor.UiDocFixtures.json;
import static com.openmason.main.systems.uiEditor.UiDocFixtures.on;
import static com.openmason.main.systems.uiEditor.UiDocFixtures.record;
import static com.openmason.main.systems.uiEditor.UiDocFixtures.some;
import static com.openmason.main.systems.uiEditor.UiDocFixtures.texts;
import static com.openmason.main.systems.uiEditor.UiDocFixtures.value;
import static com.openmason.main.systems.uiEditor.UiDocFixtures.words;

/**
 * Edits of UI documents, one a line ({@code *.steps}). The answer is what the document is afterwards: the digest of the file it would be saved as
 * ("~": of what it holds, when it cannot be saved), "*" for unsaved, how many steps can be undone and redone, what is selected and the label of
 * the last step; "." when that is all as it was. Then what the edit gave ("->") and what the status line says ("!").
 *
 * <p>In a list of elements "@7" is the element at place 7 of the document, counted around, so that random steps find one.
 */
class UiDocSteps implements UiDocFixtures.Answer {

    private static final Path REPOSITORY = Path.of("..");

    protected final Map<String, UiEditorDocument> docs = new LinkedHashMap<>();
    protected final Map<String, OmuiArchive> kept = new HashMap<>();
    private final Map<String, UiHistory.Checkpoint> checkpoints = new HashMap<>();
    private final Map<UiEditorDocument, TimelineSession> sessions = new HashMap<>();
    private final Map<String, AssetEdit> edits = new HashMap<>();
    protected UiEditorDocument doc;
    protected OmuiArchive clipboard;
    private String before = "";

    @Override
    public String to(String line) throws Exception {
        if (doc != null) doc.setLastMessage(null);
        String made = step(words(line)), state = state();
        String said = doc == null || doc.lastMessage() == null ? "" : " ! " + doc.lastMessage();
        String now = state.equals(before) ? "." : state;
        before = state;
        return now + (made == null ? "" : " -> " + made) + said;
    }

    protected String state() throws Exception {
        if (doc == null) return "-";
        UiHistory h = doc.history();
        return digest(doc.archive()) + (doc.isDirty() ? "* " : " ") + h.undoLabels().size() + "/" + h.redoLabels().size() + " " + list(doc.selection())
                + (h.undoLabel() == null ? "" : " " + h.undoLabel());
    }

    protected static String list(Iterable<String> all) {
        return "[" + String.join(",", all) + "]";
    }

    // ── Words ────────────────────────────────────────────────────────────

    protected String id(String word) {
        if (!word.startsWith("@")) return word;
        int slash = word.indexOf('/');
        List<String> ids = UiTree.ids(doc.archive().document().root());
        return ids.get(i(slash < 0 ? word.substring(1) : word.substring(1, slash)) % ids.size()) + (slash < 0 ? "" : word.substring(slash));
    }

    protected List<String> ids(String word) {
        return word.startsWith("[") ? texts(word).stream().map(this::id).toList() : List.of(id(word));
    }

    /** parent, slot or "-", index or "end". */
    protected NodeLocation at(List<String> s, int from) {
        return new NodeLocation(id(s.get(from)), some(s.get(from + 1)), s.get(from + 2).equals("end") ? Integer.MAX_VALUE : i(s.get(from + 2)));
    }

    /** "ui:" is a document of engine-ui's tests, "game:" one of the game's, "editor:" another file for tests of the editor, anything else a file beside the scripts. */
    protected static Path file(String name) {
        if (name.startsWith("ui:")) return REPOSITORY.resolve("openmason-engine/engine-ui/src/test/resources/ui").resolve(name.substring(3));
        if (name.startsWith("editor:")) return UiDocFixtures.FILES.resolveSibling(name.substring(7));
        if (name.startsWith("game:")) return REPOSITORY.resolve("test-fixtures/stonebreak/resources").resolve(name.substring(5));
        return UiDocFixtures.FILES.resolve(name);
    }

    private static Map<String, UiValue> declarations(String s) {
        Map<String, UiValue> out = new LinkedHashMap<>();
        json(s).fields().forEachRemaining(e -> out.put(e.getKey(), e.getValue().isNull() ? UiValue.NULL : value(e.getValue().toString())));
        return out;
    }

    private static List<UiDocument.Param> params(String s) {
        List<UiDocument.Param> out = new ArrayList<>();
        json(s).forEach(p -> out.add(new UiDocument.Param(p.get(0).asText(), ValueType.fromWire(p.get(1).asText()))));
        return out;
    }

    private static UnaryOperator<UiNode> init(String s) {
        JsonNode j = json(s);
        return n -> {
            if (j.has("props")) n = Nodes.withProps(n, declarations(j.get("props").toString()));
            if (j.has("style")) n = Nodes.withStyle(n, declarations(j.get("style").toString()));
            return j.has("classes") ? Nodes.withClasses(n, texts(j.get("classes").toString())) : n;
        };
    }

    // ── Steps ────────────────────────────────────────────────────────────

    protected void show(String name, UiEditorDocument next) {
        docs.put(name, next);
        doc = next;
    }

    /** What the line gave, or null. */
    protected String step(List<String> s) throws Exception {
        UiCommand c = command(s);
        if (c != null) {
            doc.execute(c);
            return null;
        }
        switch (s.get(0)) {
            case "open" -> show(s.get(1), new UiEditorDocument(OmuiReader.read(file(s.get(2))).archive(), file(s.get(2)), UiEditorDocument.Origin.FILE, null));
            case "fresh" -> show(s.get(1), new UiEditorDocument(OmuiReader.read(file(s.get(2))).archive(), null, UiEditorDocument.Origin.NEW, null));
            case "doc" -> doc = docs.get(s.get(1));
            case "file" -> { // the file it would be saved as
                byte[] bytes = OmuiWriter.write(doc.archive());
                if (UiDocFixtures.RECORD) Files.write(file(s.get(1)), bytes);
                else org.junit.jupiter.api.Assertions.assertArrayEquals(Files.readAllBytes(file(s.get(1))), bytes);
            }
            case "keep" -> kept.put(s.get(1), doc.archive());
            case "undo" -> { return "" + doc.undo(); }
            case "redo" -> { return "" + doc.redo(); }
            case "end" -> doc.endInteraction();
            case "saved" -> doc.savedTo(Path.of("saved.omui"), doc.archive());
            case "checkpoint" -> checkpoints.put(s.get(1), doc.checkpoint());
            case "rollback" -> { return "" + doc.rollbackTo(checkpoints.get(s.get(1))); }
            case "fill" -> {
                for (int n = 0; n < i(s.get(1)); n++) {
                    doc.execute(DocumentCommands.setDisplayName("Name " + n));
                    doc.endInteraction();
                }
            }
            case "labels" -> { return list(doc.history().undoLabels()) + " " + list(doc.history().redoLabels()); }
            case "earlier" -> { return list(doc.history().recentStates().stream().map(UiDocFixtures::digest).toList()); }
            case "title" -> { return doc.title(); }
            case "select" -> doc.select(ids(s.get(1)));
            case "toggle" -> doc.toggle(id(s.get(1)));
            case "add" -> doc.addToSelection(id(s.get(1)));
            case "prune" -> doc.pruneSelection(k -> !texts(s.get(1)).contains(k));
            case "primary" -> { return "" + doc.primary(); }

            // The tree
            case "ids" -> { return list(UiTree.ids(doc.archive().document().root())); }
            case "where" -> {
                NodeLocation at = UiTree.locate(doc.archive().document().root(), id(s.get(1)));
                return (at == null ? "nowhere" : at.parentId() + " " + (at.slot() == null ? "-" : at.slot()) + " " + at.index()) + " "
                        + list(UiTree.pathTo(doc.archive().document().root(), id(s.get(1))));
            }
            case "topmost" -> { return list(UiTree.topmost(doc.archive().document().root(), ids(s.get(1)))); }
            case "contains" -> { return "" + UiTree.contains(doc.archive().document().root(), id(s.get(1)), id(s.get(2))); }
            case "holds" -> { return "" + NodeCommands.acceptsChildren(s.get(1)); }
            case "under" -> {
                return list(OverrideCommands.under(UiTree.find(doc.archive().document().root(), id(s.get(1))).instance(), some(s.get(2))).stream()
                        .map(UiNode.InstanceOverride::target).toList());
            }

            // The clipboard
            case "copy" -> {
                OmuiArchive made = UiClipboard.copy(doc.archive(), ids(s.get(1)));
                if (made == null) return "nothing";
                clipboard = made;
                String text = UiClipboard.toText(made);
                OmuiArchive back = UiClipboard.fromText("" + text);
                return made.document().root().children().size() + " " + digest(made) + " "
                        + (text == null ? "no text" : digest(UiDocFixtures.utf8(text)) + " " + digest(back));
            }
            case "fromtext" -> { return UiClipboard.fromText(some(s.get(1))) == null ? "nothing" : "something"; }

            // The timeline
            case "at" -> session().setPlayhead(d(s.get(1)));
            case "keys" -> {
                session().selection.clear();
                for (JsonNode k : json(s.get(1))) session().selection.add(new KeyId(new TrackId(k.get(0).asText(), k.get(1).asText()), k.get(2).asDouble()));
                return timeline();
            }
            case "track" -> session().selectedTrack = s.get(1).equals("-") ? null : new TrackId(s.get(1), s.get(2));
            case "retain" -> {
                session().retain(clip(s.get(1)));
                return timeline();
            }
            case "deletekeys" -> { return gesture(session().deleteSelected(clip(s.get(1)))); }
            case "copykeys" -> { return session().copy(clip(s.get(1))) + " " + TimelineSession.canPaste(); }
            case "pastekeys" -> { return gesture(session().paste(clip(s.get(1)))); }
            case "keyhere" -> { return gesture(session().keyAtPlayhead(clip(s.get(1)), new TrackId(s.get(2), s.get(3)), null)); }
            case "easekeys" -> { return gesture(session().setEasing(clip(s.get(1)), easing(s.get(2)))); }
            case "valueat" -> {
                UiValue v = TimelineSession.valueAt(clip(s.get(1)), new TrackId(s.get(2), s.get(3)), d(s.get(4)), null);
                return v == null ? "none" : new String(com.openmason.engine.format.omui.io.CanonicalJson.write(v), java.nio.charset.StandardCharsets.UTF_8);
            }
            case "movedkeys" -> {
                List<KeyId> keys = List.copyOf(session().selection);
                try {
                    return keys(ClipEdits.moveKeys(clip(s.get(1)), keys, d(s.get(2))).keys());
                } catch (IllegalArgumentException e) {
                    return e.getMessage();
                }
            }
            default -> throw new AssertionError("what is " + s.get(0));
        }
        return null;
    }

    /** The command a line is, or null when it is none. */
    protected UiCommand command(List<String> s) throws Exception {
        return switch (s.get(0)) {
            case "both" -> { // label ; command ; command ...
                List<UiCommand> all = new ArrayList<>();
                List<List<String>> parts = UiDocFixtures.parts(s, 1);
                for (List<String> part : parts.subList(1, parts.size())) all.add(command(part));
                yield UiCommand.compound(parts.getFirst().getFirst(), all);
            }

            // Nodes
            case "create" -> NodeCommands.create(s.get(1), at(s, 2), s.size() > 5 ? init(s.get(5)) : null);
            case "insert" -> NodeCommands.insert(s.get(1), record(UiNode.class, s.get(2)), at(s, 3));
            case "delete" -> NodeCommands.delete(ids(s.get(1)));
            case "move" -> NodeCommands.move(ids(s.get(1)), at(s, 2));
            case "reorder" -> NodeCommands.reorder(id(s.get(1)), i(s.get(2)));
            case "toend" -> NodeCommands.reorderToEnd(id(s.get(1)), on(s.get(2)));
            case "duplicate" -> NodeCommands.duplicate(ids(s.get(1)));
            case "wrap" -> NodeCommands.wrap(ids(s.get(1)), s.get(2));
            case "rename" -> NodeCommands.rename(id(s.get(1)), some(s.get(2)));
            case "prop" -> NodeCommands.setProp(ids(s.get(1)), s.get(2), value(s.get(3)));
            case "style" -> NodeCommands.setStyle(ids(s.get(1)), s.get(2), value(s.get(3)));
            case "styles" -> NodeCommands.setStyle(ids(s.get(1)), declarations(s.get(2)), s.get(3));
            case "classes" -> NodeCommands.setClasses(id(s.get(1)), texts(s.get(2)));
            case "source" -> NodeCommands.setDataSource(id(s.get(1)), some(s.get(2)));
            case "bind" -> NodeCommands.setBinding(id(s.get(1)), s.get(2), s.get(3).equals("null") ? null : record(UiNode.UiBinding.class, s.get(3)));

            // Instances
            case "param" -> OverrideCommands.setParam(id(s.get(1)), s.get(2), value(s.get(3)));
            case "oprop" -> OverrideCommands.setProp(id(s.get(1)), s.get(2), value(s.get(3)));
            case "ostyle" -> OverrideCommands.setStyle(id(s.get(1)), declarations(s.get(2)), s.get(3));
            case "oclasses" -> OverrideCommands.setClasses(id(s.get(1)), texts(s.get(2)), texts(s.get(3)));
            case "oreset" -> OverrideCommands.reset(id(s.get(1)));

            // The document
            case "displayname" -> DocumentCommands.setDisplayName(s.get(1));
            case "cparam" -> DocumentCommands.setComponentParam(s.get(1), ValueType.fromWire(s.get(2)), value(s.get(3)), i(s.get(4)));
            case "nocparam" -> DocumentCommands.removeComponentParam(s.get(1));
            case "cevent" -> DocumentCommands.setComponentEvent(s.get(1), params(s.get(2)));
            case "nocevent" -> DocumentCommands.removeComponentEvent(s.get(1));
            case "cslot" -> DocumentCommands.setComponentSlot(s.get(1), id(s.get(2)));
            case "nocslot" -> DocumentCommands.removeComponentSlot(s.get(1));
            case "host" -> DocumentCommands.setHostRequirement(s.get(1).equals("provider"), s.get(2), some(s.get(3)) == null ? null : i(s.get(3)), on(s.get(4)));
            case "sheet" -> DocumentCommands.addStyleSheet(s.get(1));
            case "attach" -> DocumentCommands.attachStyleSheet(s.get(1), on(s.get(2)));
            case "movesheet" -> DocumentCommands.moveStyleSheet(s.get(1), i(s.get(2)));
            case "rule" -> DocumentCommands.addRule(s.get(1), s.get(2), declarations(s.get(3)));
            case "norule" -> DocumentCommands.removeRule(s.get(1), i(s.get(2)));
            case "moverule" -> DocumentCommands.moveRule(s.get(1), i(s.get(2)), i(s.get(3)));
            case "selector" -> DocumentCommands.setRuleSelector(s.get(1), i(s.get(2)), s.get(3));
            case "declare" -> DocumentCommands.setRuleDeclaration(s.get(1), i(s.get(2)), s.get(3), value(s.get(4)));
            case "transition" -> DocumentCommands.setRuleTransition(s.get(1), i(s.get(2)), s.get(3),
                    s.get(4).equals("null") ? null : record(UiStyleSheet.StyleTransition.class, s.get(4)));
            case "variable" -> DocumentCommands.setVariable(s.get(1), s.get(2), value(s.get(3)));
            case "codebehind" -> DocumentCommands.setCodeBehind(some(s.get(1)));
            case "script" -> DocumentCommands.setScript(s.get(1), s.get(2));
            case "newcodebehind" -> DocumentCommands.createCodeBehind(s.get(1), s.get(2));
            case "graphs" -> DocumentCommands.replaceGraphs(kept.get(s.get(1)), some(s.get(2)) == null ? null : kept.get(s.get(2)));
            case "putclip" -> DocumentCommands.putClip(record(UiAnimationClip.class, s.get(1)));
            case "dependency" -> DocumentCommands.ensureDependency(record(UiDependency.class, s.get(1)));
            case "instance" -> {
                List<UiDependency> rows = new ArrayList<>();
                json(s.get(2)).forEach(r -> rows.add(record(UiDependency.class, r.toString())));
                yield DocumentCommands.addInstance(s.get(1), rows, at(s, 3));
            }
            case "renameasset" -> {
                try {
                    yield DocumentCommands.assetEdit(RelinkOperations.rename(doc.archive(), s.get(1), s.get(2)));
                } catch (UiFormatException e) {
                    yield UiCommand.of("Rename", ctx -> { throw new com.openmason.main.systems.uiEditor.command.UiCommandException(e.getMessage()); });
                }
            }
            case "plan" -> { // worked out now, done by "planned"
                edits.put(s.get(1), RelinkOperations.rename(doc.archive(), s.get(2), s.get(3)));
                yield UiCommand.of("Nothing", ctx -> { });
            }
            case "planned" -> DocumentCommands.assetEdit(edits.get(s.get(1)));

            // Clips and state machines
            case "clip" -> AnimationCommands.addClip(s.get(1), d(s.get(2)));
            case "renameclip" -> AnimationCommands.renameClip(s.get(1), s.get(2));
            case "removeclip" -> AnimationCommands.removeClip(s.get(1));
            case "machine" -> AnimationCommands.addStateMachine(s.get(1), UiStateMachine.Driver.valueOf(s.get(2).toUpperCase(Locale.ROOT)), some(s.get(3)));
            case "putmachine" -> AnimationCommands.putStateMachine(record(UiStateMachine.class, s.get(1)), some(s.get(2)));
            case "nomachine" -> AnimationCommands.removeStateMachine(s.get(1));
            case "c" -> { // clip, merge key, label ; edit ; edit ...
                List<List<String>> parts = UiDocFixtures.parts(s, 1);
                List<String> what = parts.getFirst();
                yield AnimationCommands.editClip(what.get(2), what.get(0), some(what.get(1)), clip -> {
                    for (List<String> part : parts.subList(1, parts.size())) clip = clipEdit(clip, part);
                    return clip;
                });
            }

            case "paste" -> UiClipboard.paste(clipboard, at(s, 1));
            case "editor" -> UiCommand.of("Editor entry", ctx -> ctx.setDoc(ctx.doc().withEditorEntry(s.get(1), UiBytes.utf8(s.get(2)))));
            default -> null;
        };
    }

    // ── Clips ────────────────────────────────────────────────────────────

    private static UiEasing easing(String name) {
        for (UiEasing e : UiEasing.values()) if (e.wire().equals(name)) return e;
        return null;
    }

    private static UiAnimationClip clipEdit(UiAnimationClip c, List<String> s) {
        return switch (s.get(0)) {
            case "duration" -> ClipEdits.setDuration(c, d(s.get(1)));
            case "loop" -> ClipEdits.setLoop(c, UiAnimationClip.LoopMode.valueOf(s.get(1).toUpperCase(Locale.ROOT)));
            case "rename" -> ClipEdits.rename(c, s.get(1));
            case "track" -> ClipEdits.addTrack(c, s.get(1), s.get(2));
            case "notrack" -> ClipEdits.removeTrack(c, new TrackId(s.get(1), s.get(2)));
            case "key" -> ClipEdits.setKey(c, new TrackId(s.get(1), s.get(2)), d(s.get(3)), value(s.get(4)), easing(s.get(5)));
            case "ease" -> ClipEdits.setEasing(c, key(s), easing(s.get(4)));
            case "curve" -> {
                JsonNode b = json(s.get(4));
                yield ClipEdits.setCurve(c, key(s), b.isNull() ? null : new UiBezier(b.get(0).asDouble(), b.get(1).asDouble(), b.get(2).asDouble(), b.get(3).asDouble()));
            }
            case "value" -> ClipEdits.setValue(c, key(s), value(s.get(4)));
            case "nokey" -> ClipEdits.removeKeys(c, List.of(key(s)));
            case "movekeys" -> {
                List<KeyId> keys = new ArrayList<>();
                for (JsonNode k : json(s.get(1))) keys.add(new KeyId(new TrackId(k.get(0).asText(), k.get(1).asText()), k.get(2).asDouble()));
                yield ClipEdits.moveKeys(c, keys, d(s.get(2))).clip();
            }
            case "event" -> ClipEdits.addEvent(c, d(s.get(1)), s.get(2));
            case "noevent" -> ClipEdits.removeEvent(c, i(s.get(1)));
            case "moveevent" -> ClipEdits.moveEvent(c, i(s.get(1)), d(s.get(2)));
            default -> throw new AssertionError("what is " + s.get(0));
        };
    }

    /** target, property, time. */
    private static KeyId key(List<String> s) {
        return new KeyId(new TrackId(s.get(1), s.get(2)), d(s.get(3)));
    }

    protected TimelineSession session() {
        return sessions.computeIfAbsent(doc, k -> new TimelineSession());
    }

    protected UiAnimationClip clip(String id) {
        return doc.archive().animations().get(id);
    }

    private String gesture(UiCommand c) {
        if (c == null) return "nothing to do";
        doc.execute(c);
        return timeline();
    }

    private String timeline() {
        TrackId t = session().selectedTrack;
        return keys(session().selection) + " " + (t == null ? "-" : t.target() + "|" + t.property()) + " " + session().playhead();
    }

    private static String keys(Iterable<KeyId> all) {
        List<String> out = new ArrayList<>();
        all.forEach(k -> out.add(k.track().target() + "|" + k.track().property() + "|" + k.time()));
        return list(out);
    }
}
