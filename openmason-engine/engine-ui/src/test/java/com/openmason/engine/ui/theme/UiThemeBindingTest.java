package com.openmason.engine.ui.theme;

import com.openmason.engine.ui.data.UiValue;
import com.openmason.engine.ui.data.ValueType;
import com.openmason.engine.ui.masonry.MPainter;
import com.openmason.engine.ui.masonry.MasonryUI;
import com.openmason.engine.ui.paint.Canvas;
import com.openmason.engine.ui.paint.MasonPaint;
import com.openmason.engine.ui.paint.Typeface;
import com.openmason.engine.ui.rendering.MasonryBackend;
import com.openmason.engine.ui.runtime.UiContent;
import com.openmason.engine.ui.runtime.UiDocument;
import com.openmason.engine.ui.runtime.UiDocumentView;
import com.openmason.engine.ui.runtime.UiDocuments;
import com.openmason.engine.ui.runtime.UiDrawProvider;
import com.openmason.engine.ui.runtime.UiElement;
import com.openmason.engine.ui.runtime.UiRect;
import com.openmason.engine.ui.runtime.widget.PropertyDescriptor;
import com.openmason.engine.ui.runtime.widget.WidgetDescriptor;
import org.junit.jupiter.api.Test;

import java.io.IOException;
import java.util.ArrayList;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.function.Consumer;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertNull;
import static org.junit.jupiter.api.Assertions.assertSame;
import static org.junit.jupiter.api.Assertions.assertThrows;

/** What a game's theme may name, and that documents paint with it. What the runtime does with the names is ctest {@code ui_doc_paint_looks}. */
class UiThemeBindingTest {

    private static final int RED = 0xFFFF0000;
    private static final int GREEN = 0xFF00FF00;

    private static final WidgetDescriptor SLOT = WidgetDescriptor.of("game:Slot", 1, false, false, "test slot",
        List.of(new PropertyDescriptor("provider", ValueType.STRING, UiValue.NULL, "provider id")));

    /** A stand-in game: one surface (+ alias), one symbol, one provider-drawing widget with an old bare name. */
    private static final UiThemeProvider GAME = new UiThemeProvider() {
        @Override
        public void contribute(UiTheme.Builder t) {
            t.surface("game:glass", (c, r, s) -> MPainter.fillRect(c, r.x(), r.y(), r.width(), r.height(), RED))
                .surfaceAlias("glass", "game:glass")
                .symbol("game:dot", (c, x, y, w, h, color) -> MPainter.fillRect(c, x, y, w, h, color))
                .symbolAlias("dot", "game:dot")
                .widget(new UiThemeWidget(SLOT, p -> {
                    MPainter.fillRect(p.canvas(), p.rect().x(), p.rect().y(), p.rect().width(), p.rect().height(), RED);
                    p.provider().run();
                }, "cell", true));
        }

        @Override
        public Map<String, String> widgetAliases() {
            return Map.of("ThemeTestSlot", "game:Slot");
        }
    };

    private static void refused(Consumer<UiTheme.Builder> game) {
        assertThrows(IllegalArgumentException.class, () -> UiThemes.compose(List.of(game::accept)));
    }

    @Test
    void aGameContributesNamespacedNamesAndBareAliases() {
        UiTheme t = UiThemes.compose(List.of(GAME));
        assertSame(t.surface("game:glass"), t.surface("glass"), "the alias paints the namespaced surface");
        assertSame(t.symbol("game:dot"), t.symbol("dot"));
        assertEquals(Set.of("game:glass"), t.surfaceNames(), "aliases are not listed");
        assertEquals("game:Slot", t.canonicalType("ThemeTestSlot"));
        assertSame(t.widget("game:Slot"), t.widget("ThemeTestSlot"));
        assertNull(t.surface("hotbar"));

        refused(b -> b.surface("glass", (c, r, s) -> { }));
        refused(b -> b.surface("game:x", (c, r, s) -> { }).surfaceAlias("none", "game:x"));
        refused(b -> b.surface("game:x", (c, r, s) -> { }).surface("game:x", (c, r, s) -> { }));
        refused(b -> b.surfaceAlias("x", "game:x").surfaceAlias("x", "game:y"));
        refused(b -> b.surfaceAlias("other:x", "game:x"));
        assertThrows(IllegalArgumentException.class, () -> new UiThemeWidget(WidgetDescriptor.of("Slot", 1, false, false, "",
            List.of()), p -> { }, null, false), "a game's widgets are namespaced");
    }

    @Test
    void theRulesOfWidgetAliases() {
        for (Map<String, String> bad : List.of(Map.of("Label", "game:Slot"), Map.of("Slot", "Bare"), Map.of("a:b", "game:Slot"))) {
            assertThrows(IllegalArgumentException.class, () -> UiThemes.compose(List.of(new UiThemeProvider() {
                @Override
                public void contribute(UiTheme.Builder theme) {
                }

                @Override
                public Map<String, String> widgetAliases() {
                    return bad;
                }
            })), bad.toString());
        }
    }

    @Test
    void documentsPaintWithTheThemeAndTheProvidersOfTheirOptions() throws IOException {
        List<String> calls = new ArrayList<>();
        UiDrawProvider recorder = new UiDrawProvider() {
            @Override
            public void prepare(UiElement element, UiRect rect, float scale) {
                calls.add("prepare:" + element.key() + " " + rect.y());
            }

            @Override
            public void draw(Canvas canvas, UiElement element, UiRect rect, float scale) {
                calls.add("draw:" + element.key() + " " + rect.y());
                MPainter.fillRect(canvas, rect.x(), rect.y(), 5, 5, GREEN);
            }
        };
        String json = """
            {"manifest": {"documentId": "t:ui/a"}, "document": {"root": {"id": "root", "type": "Box", "children": [
               {"id": "pane", "type": "Box", "style": {"width": 20, "height": 20, "-sb-surface": "glass"}},
               {"id": "provided", "type": "DrawProvider", "props": {"provider": "rec"}, "style": {"width": 20, "height": 20}}]}}}
            """;
        try (UiDocument document = UiDocument.json(UiContent.EMPTY, json, false);
             UiDocumentView view = UiDocuments.open(document, UiDocuments.Options.of(null, Map.of("rec", recorder))
                 .withTheme(UiThemes.compose(List.of(GAME))));
             MasonPaint.Surface surface = MasonPaint.Surface.raster(40, 60)) {
            surface.clear(0xFF000000);
            view.layout(40, 60, 1, 1);
            view.prepareProviders();
            view.paint(new MasonryUI(onto(surface)));
            assertEquals(List.of("prepare:provided 20.0", "draw:provided 20.0"), calls);
            assertEquals(RED, surface.colorAt(10, 10), "the game's theme paints the aliased surface");
            assertEquals(GREEN, surface.colorAt(2, 22));
        }
    }

    private static MasonryBackend onto(MasonPaint.Surface surface) {
        return new MasonryBackend() {
            @Override
            public Canvas getCanvas() {
                return surface.canvas();
            }

            @Override
            public boolean isAvailable() {
                return true;
            }

            @Override
            public Typeface typeface() {
                return null;
            }

            @Override
            public void beginFrame(int width, int height, float pixelRatio) {
            }

            @Override
            public void endFrame() {
            }

            @Override
            public void dispose() {
            }
        };
    }
}
