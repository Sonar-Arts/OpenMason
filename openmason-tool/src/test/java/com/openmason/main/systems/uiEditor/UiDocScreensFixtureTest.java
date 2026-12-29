package com.openmason.main.systems.uiEditor;

import com.fasterxml.jackson.databind.JsonNode;
import com.fasterxml.jackson.databind.node.ObjectNode;
import com.openmason.engine.ui.hosting.UiDocuments;
import com.openmason.engine.ui.masonry.textures.MTextureCache;
import com.openmason.engine.ui.paint.Typeface;
import com.openmason.engine.ui.runtime.UiDocumentInstance;
import com.openmason.engine.ui.runtime.UiElement;
import com.openmason.engine.ui.runtime.UiMetrics;
import com.openmason.engine.ui.runtime.UiRect;
import com.openmason.main.systems.target.GameUiFixtures;
import com.openmason.main.systems.uiEditor.canvas.DropTargets;
import com.openmason.main.systems.uiEditor.ops.UiInspector;
import org.junit.jupiter.api.Test;

import java.io.IOException;
import java.io.UncheckedIOException;
import java.util.ArrayList;
import java.util.HashSet;
import java.util.List;
import java.util.Map;
import java.util.TreeMap;
import java.util.function.Supplier;

import static com.openmason.main.systems.uiEditor.UiDocFixtures.digest;
import static com.openmason.main.systems.uiEditor.UiDocFixtures.f;
import static com.openmason.main.systems.uiEditor.UiDocFixtures.on;
import static com.openmason.main.systems.uiEditor.UiDocFixtures.texts;

/**
 * What only shows on a document that is laid out: where a drop goes, and what tools read of its elements ({@code *.screens};
 * {@link UiDocFixtures}); ctest {@code editor_uidoc_replay_screens}.
 */
class UiDocScreensFixtureTest {

    @Test
    void theyLookAsInThisEditor() throws Exception {
        UiDocFixtures.answerAll(".screens", Screens::new);
    }

    private static final class Screens extends UiDocSteps {
        private UiDocumentInstance ui;

        @Override
        protected String step(List<String> s) throws Exception {
            return switch (s.get(0)) {
                case "lay" -> { // width, height, UI scale, pixel ratio
                    ui = UiDocuments.open(doc.archive(), List.of(), new MTextureCache(), Screens::font, Map.of()).instance();
                    ui.layout(new UiMetrics(f(s.get(1)), f(s.get(2)), f(s.get(3)), f(s.get(4))));
                    List<String> out = new ArrayList<>();
                    for (UiElement e : ui.elements()) {
                        UiRect r = e.rect();
                        out.add(e.key() + " " + r.x() + " " + r.y() + " " + r.width() + " " + r.height());
                    }
                    yield String.join(" | ", out);
                }
                case "drop" -> { // x, y, what is dragged
                    DropTargets.Drop d = DropTargets.resolve(ui, doc.archive().document().root(), f(s.get(1)), f(s.get(2)), new HashSet<>(texts(s.get(3))));
                    yield d == null ? "nowhere" : d.containerKey() + " " + d.location().parentId() + " " + d.location().index() + " " + d.x0() + " " + d.y0() + " " + d.x1() + " " + d.y1();
                }
                case "tree" -> read(() -> UiInspector.tree(doc.archive(), ui, on(s.get(1))));
                case "element" -> read(() -> UiInspector.element(doc.archive(), ui, id(s.get(1)), on(s.get(2))));
                case "sheets" -> read(() -> UiInspector.styleSheets(doc.archive(), ui, id(s.get(1))));
                default -> super.step(s);
            };
        }

        /** The computed style comes in another order each time the JVM starts: by name here. */
        private static JsonNode sorted(JsonNode n) {
            if (n.get("computed") instanceof ObjectNode style) {
                Map<String, JsonNode> byName = new TreeMap<>();
                style.fields().forEachRemaining(e -> byName.put(e.getKey(), e.getValue()));
                style.removeAll();
                style.setAll(byName);
            }
            return n;
        }

        private static Typeface font() {
            try {
                return GameUiFixtures.loadTypeface();
            } catch (IOException e) {
                throw new UncheckedIOException(e);
            }
        }

        private static String read(Supplier<JsonNode> it) {
            byte[] text;
            try {
                text = UiDocFixtures.ordered(sorted(it.get()));
            } catch (IllegalArgumentException e) {
                return e.getMessage();
            }
            UiDocFixtures.dump(digest(text), text);
            return text.length + " " + digest(text);
        }
    }
}
