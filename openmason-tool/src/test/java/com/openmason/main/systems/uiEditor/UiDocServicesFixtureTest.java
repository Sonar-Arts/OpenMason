package com.openmason.main.systems.uiEditor;

import com.openmason.api.target.GameTarget;
import com.openmason.api.target.ResourceRoot;
import com.openmason.api.target.UiDeployLayout;
import com.openmason.api.target.UiHostSource;
import com.openmason.engine.format.omui.OmuiArchive;
import com.openmason.engine.format.omui.UiBytes;
import com.openmason.engine.format.omui.UiDependency;
import com.openmason.engine.format.omui.UiDiagnostic;
import com.openmason.engine.format.omui.UiFormatException;
import com.openmason.engine.format.omui.UiHostProfile;
import com.openmason.engine.format.omui.UiSpriteSheet;
import com.openmason.engine.format.omui.io.CanonicalJson;
import com.openmason.engine.format.omui.io.SpriteSheetCodec;
import com.openmason.engine.ui.assets.AssetSource;
import com.openmason.engine.ui.assets.export.ExportMode;
import com.openmason.engine.ui.data.FixtureHost;
import com.openmason.engine.ui.data.UiHost;
import com.openmason.engine.ui.paint.Typeface;
import com.openmason.main.systems.target.TestGameTargets;
import com.openmason.main.systems.uiEditor.command.UiCommand;
import com.openmason.main.systems.uiEditor.command.UiCommandException;
import com.openmason.main.systems.uiEditor.document.UiEditorDocument;
import com.openmason.main.systems.uiEditor.service.SpriteSheetDraft;
import com.openmason.main.systems.uiEditor.service.UiDiagnosticsService;
import com.openmason.main.systems.uiEditor.service.UiDocumentService;
import com.openmason.main.systems.uiEditor.service.UiDocumentTemplates;
import com.openmason.main.systems.uiEditor.service.UiGameDeploy;
import com.openmason.main.systems.uiEditor.service.UiImageAssets;
import com.openmason.main.systems.uiEditor.service.UiProjectContext;
import com.openmason.main.systems.uiEditor.service.UiRecoveryService;
import com.openmason.main.systems.uiEditor.timeline.TimelineViewState;
import com.openmason.main.systems.uiEditor.view.DocumentViewState;
import com.openmason.main.systems.uiEditor.view.ResolutionPreset;
import com.openmason.main.systems.uiEditor.view.WorkspaceStamp;
import org.junit.jupiter.api.AfterEach;
import org.junit.jupiter.api.Test;
import org.junit.jupiter.api.io.TempDir;

import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.attribute.FileTime;
import java.util.ArrayList;
import java.util.HashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.TreeSet;

import static com.openmason.main.systems.uiEditor.UiDocFixtures.digest;
import static com.openmason.main.systems.uiEditor.UiDocFixtures.f;
import static com.openmason.main.systems.uiEditor.UiDocFixtures.i;
import static com.openmason.main.systems.uiEditor.UiDocFixtures.on;
import static com.openmason.main.systems.uiEditor.UiDocFixtures.some;

/**
 * Open documents and their files: new, saved, exported, imported, recovered, deployed; their view, the project's files and images, what is
 * wrong with them, and sprite sheets being edited ({@code *.files}; {@link UiDocFixtures}); ctest {@code editor_uidoc_replay_files}.
 */
class UiDocServicesFixtureTest {

    @TempDir
    Path temp;

    @AfterEach
    void noGame() {
        TestGameTargets.clearShared();
    }

    @Test
    void theFilesAreWhatThisEditorMakes() throws Exception {
        UiDocFixtures.answerAll(".files", () -> new Services(temp));
    }

    private static final class Services extends UiDocProjectSteps {

        private final Path recovery;
        private UiDocumentService service;
        private final Map<UiEditorDocument, DocumentViewState> views = new HashMap<>();
        private final UiDiagnosticsService diagnostics = new UiDiagnosticsService(project);
        private UiGameDeploy.Plan plan;
        private SpriteSheetDraft draft;

        Services(Path temp) {
            super(temp);
            TestGameTargets.clearShared();
            recovery = folder.resolveSibling(folder.getFileName() + "-recovery");
            start();
        }

        /** An editor that starts: what was open is gone, as after a crash. */
        private void start() {
            service = new UiDocumentService(project, new UiRecoveryService(recovery));
            service.setWorkspaceStamp(d -> WorkspaceStamp.stamp(d, view(d)));
            service.setEditorStamps(d -> {
                UiBytes timeline = view(d).timeline.stamp(d.archive());
                return timeline == null ? Map.of() : Map.of(TimelineViewState.ENTRY, timeline);
            });
            docs.clear();
            doc = null;
        }

        private DocumentViewState view(UiEditorDocument d) {
            return views.computeIfAbsent(d, WorkspaceStamp::restore);
        }

        private Path at(String relative) {
            return folder.resolve(relative);
        }

        private String opened(String name, UiDocumentService.OpenResult r) {
            if (r.error() != null) return tidy(r.error());
            docs.put(name, r.document());
            doc = r.document();
            return doc.origin().name().toLowerCase(Locale.ROOT) + (r.recovery() == null ? "" : " recovery of " + r.recovery().title());
        }

        private String saved(String why) {
            return why == null ? "saved " + place(doc.file()) : tidy(why);
        }

        private String place(Path p) {
            return p == null ? "nowhere" : tidy(p.toString());
        }

        private static String findings(List<UiDiagnostic> all) {
            List<String> out = new ArrayList<>();
            for (UiDiagnostic d : all) out.add(d.severity() + " " + d.code() + " " + d.entry() + d.pointer() + " " + d.message());
            return out.size() + (out.isEmpty() ? "" : " " + String.join(" | ", out));
        }

        @Override
        protected String step(List<String> s) throws Exception {
            String made = files(s);
            if (doc != null && doc.lastMessage() != null) doc.setLastMessage(tidy(doc.lastMessage()));
            return made;
        }

        private String files(List<String> s) throws Exception {
            switch (s.get(0)) {
                // Open ones
                case "new" -> {
                    doc = service.create(UiDocumentTemplates.valueOf(s.get(2).toUpperCase(Locale.ROOT)), s.get(3), s.get(4));
                    docs.put(s.get(1), doc);
                }
                case "openfile" -> { return opened(s.get(1), service.open(at(s.get(2)))); }
                case "doc" -> {
                    doc = docs.get(s.get(1));
                    service.activate(doc);
                }
                case "close" -> {
                    service.close(docs.remove(s.get(1)));
                    doc = service.active();
                }
                case "closekeep" -> {
                    boolean kept = service.closeKeepingRecovery(docs.remove(s.get(1)));
                    doc = service.active();
                    return "" + kept;
                }
                case "tabs" -> {
                    return list(service.documents().stream().map(UiEditorDocument::title).toList()) + " " + (service.active() == null ? "-" : service.active().title())
                            + " unsaved " + list(service.dirtyDocuments().stream().map(UiEditorDocument::title).toList());
                }
                case "session" -> start();

                // Saved, exported, imported
                case "save" -> { return saved(service.save(doc)); }
                case "saveas" -> { return saved(service.saveAs(doc, at(s.get(1)))); }
                case "target" -> { return place(service.defaultTarget(doc)) + " " + place(service.defaultExportTarget(doc)); }
                case "stampschanged" -> { return "" + service.editorStampsChanged(doc); }
                case "export" -> {
                    UiDocumentService.ExportResult r = service.export(doc, at(s.get(2)), mode(s.get(1)));
                    return (r.error() == null ? "written" : tidy(r.error())) + " " + findings(r.diagnostics()) + (r.hostCheck() == null ? "" : " " + check(r.hostCheck()));
                }
                case "import" -> { return opened(s.get(1), s.size() > 3 ? service.importIntoProject(at(s.get(2)), at(s.get(3))) : service.importIntoProject(at(s.get(2)))); }
                case "importtarget" -> { return place(service.importTarget(at(s.get(1)))); }

                // Recovery
                case "recover" -> { return "" + service.recovery().write(doc); }
                case "tick" -> service.tick(Double.parseDouble(s.get(1)));
                case "slots" -> {
                    List<String> out = new ArrayList<>();
                    for (UiRecoveryService.Slot slot : service.recovery().slots()) out.add(told(slot));
                    return out.size() + " " + String.join(" | ", new TreeSet<>(out));
                }
                case "restore" -> {
                    return "" + service.restore(doc, slot(s.get(1)));
                }
                case "recovered" -> { return opened(s.get(1), service.openRecovered(slot(s.get(2)))); }
                case "discard" -> service.recovery().clear(slot(s.get(1)));
                case "wait" -> Thread.sleep(5); // so that the next copy is the later one
                case "longago" -> Files.setLastModifiedTime(at(s.get(1)), FileTime.fromMillis(1000));

                // How it is looked at
                case "view" -> look(view(doc), s);
                case "viewed" -> {
                    views.remove(doc);
                    return told(view(doc));
                }
                case "stamp" -> { return told(WorkspaceStamp.stamp(doc, view(doc))) + " " + told(view(doc).timeline.stamp(doc.archive())); }
                case "resolution" -> {
                    ResolutionPreset p = ResolutionPreset.of(i(s.get(1)), i(s.get(2)));
                    return p.label + ", " + p.note;
                }

                // The project
                case "entries" -> {
                    List<String> out = new ArrayList<>();
                    for (UiProjectContext.Entry e : project.entries(true)) {
                        out.add(e.kind().name().toLowerCase(Locale.ROOT) + " " + e.relative() + " " + (e.documentId() == null ? "-" : e.documentId()) + " " + e.label());
                    }
                    return out.size() + " " + String.join(" | ", out);
                }
                case "convention" -> { return place(project.conventionPath(s.get(1))); }
                case "relative" -> { return "" + project.relative(at(s.get(1))); }
                case "rows" -> { return rows(project.componentRows(s.get(1))); }
                case "images" -> {
                    List<String> out = new ArrayList<>();
                    for (UiImageAssets.ProjectImage p : UiImageAssets.projectImages(project)) out.add(p.kind().wire() + " " + p.relative() + " " + p.id());
                    return out.size() + " " + String.join(" | ", out);
                }
                case "choices" -> {
                    List<String> out = new ArrayList<>();
                    for (UiImageAssets.ImageChoice c : UiImageAssets.choices(doc.archive(), project.sources())) {
                        out.add(c.ref() + " " + c.group() + " " + c.label() + " " + c.kind().wire() + (c.skin() ? " skin" : ""));
                    }
                    return out.size() + " " + String.join(" | ", out);
                }
                case "editable" -> {
                    UiImageAssets.EditableTexture t = UiImageAssets.editableTexture(doc.archive(), some(s.get(1)), project);
                    return (t.textureId() == null ? "-" : t.textureId()) + " " + place(t.file()) + (t.container() ? " container" : "") + (t.problem() == null ? "" : " " + t.problem());
                }
                case "addimage", "addsheet", "newsheet", "savesheet" -> {
                    try {
                        doc.execute(images(s));
                    } catch (IOException | UiCommandException e) {
                        return tidy(e.getMessage());
                    }
                }
                case "diagnostics" -> {
                    List<String> out = new ArrayList<>();
                    for (UiDiagnosticsService.Finding t : diagnostics.findings(doc.archive(), null)) {
                        out.add((t.severity() + " " + t.source()).toLowerCase(Locale.ROOT) + " " + (t.element() == null ? "-" : t.element()) + " " + t.message() + " (" + t.detail() + ") "
                                + t.line() + " " + (t.chunk() == null ? "-" : t.chunk()));
                    }
                    return out.size() + " " + String.join(" | ", out);
                }

                // The game
                case "game" -> { // its host's fixture and resources, or none
                    if (s.get(1).equals("-")) TestGameTargets.clearShared();
                    else TestGameTargets.installShared(game(s.get(1)));
                }
                case "deploy" -> {
                    try {
                        plan = service.planDeploy(doc, mode(s.get(1)), at("Game"));
                    } catch (UiFormatException e) {
                        return e.getMessage();
                    } catch (IllegalStateException e) {
                        return tidy(e.getMessage());
                    }
                    List<String> files = new ArrayList<>();
                    for (UiGameDeploy.DeployFile file : plan.files()) files.add(place(file.target()) + ":" + digest(file.bytes().toArray()) + (file.conflict() ? "!" : ""));
                    return plan.screenId() + " " + list(files) + " " + list(plan.notes()) + " " + check(plan.check());
                }
                case "deployed" -> {
                    try {
                        return list(UiGameDeploy.write(plan, on(s.get(1))).stream().map(this::place).toList());
                    } catch (IllegalStateException e) {
                        return tidy(e.getMessage());
                    }
                }

                case "d" -> { return draft(s.subList(1, s.size())); }
                default -> { return super.step(s); }
            }
            return null;
        }

        private static ExportMode mode(String s) {
            return s.equals("all") ? ExportMode.COLLECT_ALL : ExportMode.SHARED;
        }

        private static String check(UiGameDeploy.HostCheck c) {
            return (c.runnable() ? "runs " : "refused ") + list(c.lines());
        }

        private UiCommand images(List<String> s) throws IOException, UiCommandException {
            return switch (s.get(0)) {
                case "addimage" -> UiImageAssets.addImage(project, image(s.get(1)));
                case "addsheet" -> UiImageAssets.addSheet(project, image(s.get(1)));
                case "newsheet" -> UiImageAssets.newSheet(doc.archive(), project, s.get(1));
                default -> UiImageAssets.saveSheet(s.get(1), sheet(s.get(2)), project);
            };
        }

        private UiImageAssets.ProjectImage image(String relative) {
            return UiImageAssets.projectImages(project).stream().filter(p -> p.relative().equals(relative)).findFirst().orElseThrow();
        }

        private static UiSpriteSheet sheet(String json) throws UiFormatException {
            return SpriteSheetCodec.read(UiDocFixtures.utf8(json), "test.sprites.json");
        }

        /** Several may be written in one millisecond, so they go by title. */
        private UiRecoveryService.Slot slot(String title) {
            return service.recovery().slots().stream().filter(s -> s.title().equals(title)).findFirst().orElseThrow();
        }

        private String told(UiRecoveryService.Slot slot) throws IOException {
            return digest(service.recovery().read(slot)) + " " + place(slot.file()) + " " + slot.documentId() + " " + slot.title()
                    + (service.recovery().isOwn(slot) ? " own" : "");
        }

        private static String told(UiBytes b) {
            return b == null ? "nothing" : new String(CanonicalJson.write(com.openmason.main.systems.uiEditor.ops.UiJson.value(UiDocFixtures.json(new String(b.toArray(), java.nio.charset.StandardCharsets.UTF_8)))),
                    java.nio.charset.StandardCharsets.UTF_8).replaceAll("\\s+", " ") + digest(b.toArray());
        }

        private static String rows(List<UiDependency> rows) {
            List<String> out = new ArrayList<>();
            for (UiDependency r : rows) {
                out.add(r.id() + " " + r.kind().wire() + " " + r.mode().wire() + " " + r.sha256().substring(0, 8) + " " + r.size() + " " + r.sourceHint() + " " + r.requires());
            }
            return out.size() + " " + String.join(" | ", out);
        }

        private static void look(DocumentViewState v, List<String> s) {
            for (List<String> part : UiDocFixtures.parts(s, 1)) {
                switch (part.get(0)) {
                    case "at" -> v.transform.set(f(part.get(1)), f(part.get(2)), f(part.get(3)));
                    case "frame" -> {
                        v.frameWidth = i(part.get(1));
                        v.frameHeight = i(part.get(2));
                    }
                    case "scale" -> {
                        v.uiScale = f(part.get(1));
                        v.pixelRatio = f(part.get(2));
                    }
                    case "hide" -> v.hidden.add(part.get(1));
                    case "lock" -> v.locked.add(part.get(1));
                    case "clip" -> {
                        v.timeline.activeClip = some(part.get(1));
                        v.timeline.clip(part.get(1)).zoom = f(part.get(2));
                        v.timeline.clip(part.get(1)).scroll = f(part.get(3));
                    }
                    case "snap" -> v.timeline.snapFps = f(part.get(1));
                    default -> throw new AssertionError("what is " + part.get(0));
                }
            }
        }

        private static String told(DocumentViewState v) {
            return "frame " + v.frameWidth + " " + v.frameHeight + " scale " + v.uiScale + " " + v.pixelRatio + " " + v.scale() + " at " + v.transform.zoom() + " " + v.transform.panX() + " "
                    + v.transform.panY() + (v.fitPending ? " fit" : "") + (v.autoFit ? " auto" : "") + " hidden " + list(new TreeSet<>(v.hidden)) + " locked " + list(new TreeSet<>(v.locked))
                    + " clip " + (v.timeline.activeClip == null ? "-" : v.timeline.activeClip) + " snap " + v.timeline.snapFps + " open " + v.timeline.clip("open").zoom + " "
                    + v.timeline.clip("open").scroll;
        }

        // ── The game ─────────────────────────────────────────────────────

        /** One that ships its UI in Game/ui of the project, with a host that offers what a fixture has. */
        private GameTarget game(String fixture) throws IOException {
            UiHost host = FixtureHost.parse(Files.readAllBytes(file(fixture)), fixture, null).host();
            Path described = file(fixture.replace(".fixture.json", ".host.json"));
            byte[] text = CanonicalJson.write(host.describe());
            if (UiDocFixtures.RECORD) Files.write(described, text);
            else org.junit.jupiter.api.Assertions.assertArrayEquals(Files.readAllBytes(described), text);
            return GameTarget.builder("demo", "Demo").namespace("demo").resources(ResourceRoot.at(at("Game"))).uiDeploy(new UiDeployLayout("/ui/")).uiHost(new Host(host)).build();
        }

        private record Host(UiHost declaration) implements UiHostSource {
            @Override
            public UiHostProfile profile() {
                return declaration.profile();
            }

            @Override
            public byte[] fixtureJson() {
                return UiDocFixtures.utf8("{}");
            }

            @Override
            public String fixtureName() {
                return "demo.fixture.json";
            }

            @Override
            public List<AssetSource> packagedAssets() {
                return List.of();
            }

            @Override
            public Typeface loadTypeface() throws IOException {
                throw new IOException("it has none");
            }
        }

        // ── A sprite sheet being edited ──────────────────────────────────

        private String draft(List<String> s) throws Exception {
            String made = null;
            switch (s.get(0)) {
                case "open" -> draft = new SpriteSheetDraft("demo:sheet", sheet(s.get(1)));
                case "reload" -> draft.reload(sheet(s.get(1)));
                case "applied" -> draft.markApplied();
                case "select" -> draft.select(some(s.get(1)));
                case "end" -> draft.endInteraction();
                case "undo" -> draft.undo();
                case "redo" -> draft.redo();
                case "add" -> made = draft.addSprite(i(s.get(1)), i(s.get(2)), i(s.get(3)), i(s.get(4)), some(s.get(5)));
                case "set" -> draft.setSprite(s.get(1), sprite(s.get(2)), some(s.get(3)));
                case "rename" -> made = "" + draft.rename(s.get(1), s.get(2));
                case "duplicate" -> draft.duplicate(s.get(1));
                case "remove" -> draft.remove(s.get(1));
                case "addskin" -> made = draft.addSkin(s.get(1));
                case "setskin" -> draft.setSkin(s.get(1), UiDocFixtures.record(UiSpriteSheet.Skin.class, s.get(2)), some(s.get(3)));
                case "size" -> draft.acceptTextureSize(i(s.get(1)), i(s.get(2)));
                case "fresh" -> made = draft.freshName(s.get(1));
                case "check" -> {
                    var c = draft.check(i(s.get(1)), i(s.get(2)));
                    made = list(new TreeSet<>(c.regionInvalid())) + " " + list(new TreeSet<>(c.sliceInvalid()));
                }
                default -> throw new AssertionError("what is " + s.get(0));
            }
            UiSpriteSheet now = draft.sheet();
            return digest(SpriteSheetCodec.write(now)) + (draft.dirty() ? "*" : "") + (draft.canUndo() ? "u" : "") + (draft.canRedo() ? "r" : "") + ". " + draft.selected() + " "
                    + list(now.sprites().stream().map(p -> p.name() + "@" + p.x() + "," + p.y() + "," + p.w() + "," + p.h()).toList()) + " "
                    + list(now.skins().stream().map(k -> k.name() + "=" + k.normal() + "/" + k.region("hover")).toList()) + (made == null ? "" : " : " + made);
        }

        private static UiSpriteSheet.Sprite sprite(String json) throws UiFormatException {
            return sheet("{\"format\":\"omui-sprites\",\"version\":1,\"texture\":\"a:b\",\"width\":64,\"height\":64,\"sprites\":[" + json + "]}").sprites().getFirst();
        }
    }
}
