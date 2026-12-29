package com.openmason.main.systems.uiEditor;

import com.fasterxml.jackson.databind.JsonNode;
import com.fasterxml.jackson.databind.node.ObjectNode;
import com.openmason.engine.format.omui.OmuiArchive;
import com.openmason.engine.format.omui.OmuiWriter;
import com.openmason.engine.format.omui.UiDependency;
import com.openmason.engine.ui.assets.ProjectFolder;
import com.openmason.engine.ui.hosting.UiDocuments;
import com.openmason.engine.ui.masonry.textures.MTextureCache;
import com.openmason.engine.ui.paint.Typeface;
import com.openmason.engine.ui.runtime.UiDocumentInstance;
import com.openmason.engine.ui.runtime.paint.UiDocumentView;
import com.openmason.main.systems.uiEditor.command.UiCommandException;
import com.openmason.main.systems.uiEditor.ops.UiInspector;
import com.openmason.main.systems.uiEditor.ops.UiOpBatch;
import com.openmason.main.systems.uiEditor.ops.UiOpException;
import com.openmason.main.systems.uiEditor.service.UiProjectContext;
import com.openmason.main.systems.uiEditor.service.UiSnapshot;
import org.junit.jupiter.api.Test;
import org.junit.jupiter.api.io.TempDir;

import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.List;
import java.util.Map;
import java.util.TreeMap;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.stream.Stream;

/**
 * Batches of the {@code ui_ops} tool and what its reading tools say, in {@code *.ops} ({@link UiDocFixtures}); ctest {@code editor_uidoc_op_replay}.
 *
 * <p>A line that is JSON is a batch. Its answer is as for the steps ({@link UiDocSteps}), with the aliases it bound, or the op that failed; a
 * batch that was not run has "refused", the op, why, and after "|" what to do instead.
 */
class UiDocOpsFixtureTest {

    @TempDir
    Path tmp;

    @Test
    void theDocumentsAreWhatThisEditorMakes() throws Exception {
        AtomicInteger scripts = new AtomicInteger();
        UiDocFixtures.answerAll(".ops", () -> new Ops(tmp.resolve("project" + scripts.incrementAndGet())));
    }

    private static final class Ops extends UiDocSteps implements UiOpBatch.Components {

        private final Path project;
        private final UiProjectContext context;
        private UiDocumentView screen;

        Ops(Path project) {
            this.project = project;
            this.context = new UiProjectContext(() -> project);
        }

        // ── What ops find outside of the document ──

        @Override
        public List<UiDependency> rows(String component) throws UiCommandException {
            try {
                return context.componentRows(component);
            } catch (IOException e) {
                throw new UiCommandException(e.getMessage(), e);
            }
        }

        @Override
        public OmuiArchive archive(String component) {
            return context.componentArchive(component);
        }

        @Override
        public UiProjectContext project() {
            return context;
        }

        // ── Lines ──

        @Override
        protected String step(List<String> s) throws Exception {
            String word = s.get(0);
            if (word.startsWith("{") || word.startsWith("[")) return batch(UiDocFixtures.json(word));
            switch (word) {
                case "open", "fresh" -> {
                    super.step(s);
                    if (context.root() != null) doc.setProject(new ProjectFolder(project));
                }
                case "put" -> put(s.get(1), Files.readAllBytes(file(s.get(2)))); // a file of the project
                case "write" -> put(s.get(1), OmuiWriter.write(doc.archive()));
                case "remove" -> Files.delete(project.resolve(s.get(1)));
                case "files" -> { return files(); }
                case "screen" -> screen(Integer.parseInt(s.get(1)), Integer.parseInt(s.get(2)), Float.parseFloat(s.get(3)));
                case "tree" -> { return seen(UiInspector.tree(doc.archive(), instance(), s.get(1).equals("1"))); }
                case "element" -> { return seen(() -> UiInspector.element(doc.archive(), instance(), s.get(1), s.get(2).equals("1"))); }
                case "sheets" -> { return seen(() -> UiInspector.styleSheets(doc.archive(), instance(), UiDocFixtures.some(s.get(1)))); }
                case "sprites" -> { return seen(UiInspector.spriteSheets(doc.archive(), context.sources())); }
                default -> { return super.step(s); }
            }
            return null;
        }

        private String batch(JsonNode json) {
            UiOpBatch batch;
            try {
                batch = UiOpBatch.parse(json);
            } catch (UiOpException e) {
                return "refused " + e.opIndex() + " " + e.getMessage() + " | " + e.hint();
            }
            boolean done = doc.execute(batch.command(this));
            if (!done) return "failed " + batch.failure().opIndex() + " " + batch.failure().op();
            return batch.opNames().size() + " " + new TreeMap<>(batch.aliases());
        }

        private void put(String relative, byte[] bytes) throws IOException {
            Path file = project.resolve(relative);
            Files.createDirectories(file.getParent());
            Files.write(file, bytes);
            context.entries(true);
            if (doc != null) doc.setProject(new ProjectFolder(project));
        }

        private String files() throws IOException {
            List<String> out = new ArrayList<>();
            try (Stream<Path> all = Files.walk(project)) {
                for (Path f : all.filter(Files::isRegularFile).toList()) {
                    out.add(project.relativize(f).toString().replace('\\', '/') + " " + UiDocFixtures.digest(Files.readAllBytes(f)));
                }
            }
            return list(out.stream().sorted().toList());
        }

        // ── What a tool reads ──

        private void screen(int width, int height, float scale) throws IOException {
            if (screen != null) screen.close();
            Typeface font = Typeface.makeFromData(Files.readAllBytes(file("game:fonts/Minecraft.ttf")));
            screen = UiDocuments.open(doc.archive(), context.sources(), new MTextureCache(), () -> font, Map.of());
            UiSnapshot.render(screen, font, width, height, scale);
        }

        private UiDocumentInstance instance() {
            return screen == null ? null : screen.instance();
        }

        private interface Question {
            JsonNode ask();
        }

        private static String seen(Question q) throws IOException {
            JsonNode found;
            try {
                found = q.ask();
            } catch (IllegalArgumentException e) {
                return "none: " + e.getMessage();
            }
            return seen(found);
        }

        /** What a client reads: the numbers as they are written, not as they are held. */
        private static String seen(JsonNode n) throws IOException {
            JsonNode read = UiDocFixtures.JSON.readTree(n.toString());
            if (read.get("computed") instanceof ObjectNode computed) { // these come in no order
                Map<String, JsonNode> sorted = new TreeMap<>();
                computed.properties().forEach(e -> sorted.put(e.getKey(), e.getValue()));
                computed.removeAll().setAll(sorted);
            }
            return new String(UiDocFixtures.ordered(read), StandardCharsets.UTF_8).replaceAll("\n *", "");
        }
    }
}
