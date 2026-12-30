package com.openmason.engine.ui.runtime;

import com.openmason.engine.ui.data.UiValue;
import com.openmason.engine.ui.runtime.anim.UiClocks;
import com.openmason.engine.ui.runtime.input.InputSettings;
import com.openmason.engine.ui.runtime.input.UiAutoClick;
import com.openmason.engine.ui.runtime.input.UiInputRouter;
import com.openmason.engine.ui.script.UiScriptDiagnostic;
import com.openmason.engine.ui.script.UiScriptDiagnostic.Code;
import com.openmason.engine.ui.script.UiScriptDiagnostic.Severity;
import com.openmason.engine.ui.script.UiScriptOptions;
import org.junit.jupiter.api.Test;

import java.io.IOException;
import java.util.Map;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertFalse;
import static org.junit.jupiter.api.Assertions.assertNotNull;
import static org.junit.jupiter.api.Assertions.assertNull;
import static org.junit.jupiter.api.Assertions.assertThrows;
import static org.junit.jupiter.api.Assertions.assertTrue;

/** The rules that the Java side of the runtime keeps to itself: bounds of records, texts, and what it checks before it asks. */
class UiValuesTest {

    private static final String BUTTONS = """
        {"manifest": {"documentId": "t:ui/a"}, "document": {"root": {"id": "root", "type": "Box", "children": [
           {"id": "a", "type": "Button", "name": "first", "style": {"width": 50, "height": 20}},
           {"id": "b", "type": "Button", "style": {"width": 50, "height": 20}}]}}}
        """;

    private static UiDocumentView buttons() throws IOException {
        try (UiDocument document = UiDocument.json(UiContent.EMPTY, BUTTONS, false)) {
            UiDocumentView view = UiDocuments.open(document, UiDocuments.Options.of(null, Map.of()));
            view.layout(200, 100, 1, 1);
            return view;
        }
    }

    @Test
    void colorsAreReadAsStyleSheetsWriteThem() {
        assertEquals(0xFF102030, StyleValues.color(UiValue.of("#102030"), 7));
        assertEquals(0x40102030, StyleValues.color(UiValue.of("#10203040"), 7), "alpha comes last in the text, first in the number");
        assertEquals(7, StyleValues.color(UiValue.of("red"), 7));
        assertEquals(7, StyleValues.color(UiValue.of("#12345"), 7));
        assertEquals(7, StyleValues.color(UiValue.of("#zzzzzz"), 7));
        assertEquals(7, StyleValues.color(null, 7));
    }

    @Test
    void metricsAndPreferencesKeepToTheirBounds() {
        assertEquals(1.5f, new UiMetrics(1280, 720, 0.75f, 2f).scale());
        assertThrows(IllegalArgumentException.class, () -> new UiMetrics(-1, 10, 1, 1));
        assertThrows(IllegalArgumentException.class, () -> new UiMetrics(10, 10, 0, 1));
        assertThrows(IllegalArgumentException.class, () -> new UiMetrics(10, 10, 1, Float.NaN));
        assertEquals(3f, new UiPreferences(true, 9f).textScale());
        assertEquals(0.5f, new UiPreferences(true, 0f).textScale());
        assertEquals(1f, new UiPreferences(true, Float.NaN).textScale());
        assertThrows(IllegalArgumentException.class, () -> new UiScriptOptions(1, 0, 0));
        UiRect r = new UiRect(10, 20, 30, 40);
        assertTrue(r.contains(10, 20) && r.contains(40, 60), "all four edges are inside");
        assertFalse(r.contains(40.1f, 60));
    }

    @Test
    void aScriptDiagnosticSaysWhereInOneLine() {
        UiScriptDiagnostic d = new UiScriptDiagnostic(Severity.ERROR, Code.RUNTIME, "main.lua", 6, "bad",
            "main.lua:6: boom\nstack traceback:\n\tmain.lua:6", "g#req");
        assertEquals("main.lua:6", d.location());
        assertEquals("boom", d.headline());
        assertEquals("ERROR RUNTIME main.lua:6 (node g#req) [bad]: boom", d.toString());
        assertEquals("main.lua", new UiScriptDiagnostic(Severity.INFO, Code.MEMORY, "main.lua", 0, null, "x").location());
    }

    @Test
    void clocksRefuseTimesThatAreNone() throws IOException {
        try (UiDocumentView view = buttons()) {
            UiClocks clocks = view.instance().clocks();
            clocks.set("battle", 2);
            clocks.advance("battle", Double.NaN);
            clocks.advance("battle", 0.5);
            assertEquals(2.5, clocks.now("battle"));
            assertThrows(IllegalArgumentException.class, () -> clocks.set("battle", Double.POSITIVE_INFINITY));
        }
    }

    @Test
    void inputSettingsReachTheDocument() throws IOException {
        try (UiDocumentView view = buttons()) {
            UiInputRouter input = view.input();
            InputSettings fast = InputSettings.DEFAULTS.withTooltipDelay(0.1);
            input.setSettings(fast);
            assertEquals(fast, input.settings());
            assertEquals(0.1, fast.tooltipDelay());
            assertEquals(InputSettings.DEFAULTS.wheelStep(), fast.wheelStep());
        }
    }

    @Test
    void autoClicksPressWhatIsDueByKeyOrName() throws IOException {
        assertNull(UiAutoClick.parse(" "));
        assertThrows(IllegalArgumentException.class, () -> UiAutoClick.parse("a"));
        try (UiDocumentView view = buttons()) {
            UiAutoClick clicks = UiAutoClick.parse("b@2, #first@1,gone@1.5");
            clicks.tick(view.instance(), view.input(), 0.5);
            assertNull(view.input().lastClick());
            clicks.tick(view.instance(), view.input(), 0.5);
            assertEquals("a", view.input().lastClick().key());
            clicks.tick(view.instance(), view.input(), 1);
            assertNotNull(view.input().lastClick());
            assertEquals("b", view.input().lastClick().key());
        }
    }
}
