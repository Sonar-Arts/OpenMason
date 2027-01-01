package com.openmason.engine.ui.diag;

import com.openmason.engine.ui.runtime.UiContent;
import com.openmason.engine.ui.runtime.UiDocument;
import com.openmason.engine.ui.runtime.UiDocumentView;
import com.openmason.engine.ui.runtime.UiDocuments;
import com.openmason.engine.ui.runtime.input.InputCapability;
import com.openmason.engine.ui.runtime.input.UiInputGate;
import org.junit.jupiter.api.Test;

import java.io.IOException;
import java.util.EnumSet;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.Set;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertFalse;
import static org.junit.jupiter.api.Assertions.assertNull;
import static org.junit.jupiter.api.Assertions.assertTrue;

/** The marshalling of the monitor and the input gate; what they do is ctest {@code ui_budgets}, {@code ui_doc_monitor} and {@code ui_input_gate}. */
class UiMonitorAndGateBindingTest {

    private static final String FIELD = """
        {"manifest": {"documentId": "t:ui/a"}, "document": {"root": {"id": "root", "type": "Box", "children": [
           {"id": "name", "type": "TextField", "style": {"width": 50, "height": 20}}]}}}
        """;

    @Test
    void theFiguresOfADocumentAreRead() throws IOException {
        try (UiDocument document = UiDocument.json(UiContent.EMPTY, FIELD, false)) {
            UiDocumentView view = UiDocuments.open(document, UiDocuments.Options.of(null, Map.of()));
            UiFrameMonitor monitor = UiFrameMonitor.attach(view.instance());
            view.frame(0.016);
            view.layout(200, 100, 1, 1);
            UiFrameMonitor.Snapshot s = monitor.snapshot();
            assertEquals(UiFrameMonitor.Kind.MENU, s.kind());
            assertEquals(1, s.frames());
            assertEquals(2, s.nodes());
            assertTrue(s.scriptBudgetMillis() > 0 && s.memoryBudgetBytes() > 0 && s.layoutBudgetMillis() > 0);
            view.close();
            assertTrue(monitor.isClosed());
            assertNull(monitor.snapshot());
        }
    }

    @Test
    void theGateNamesWhatAHostLacks() throws IOException {
        try (UiDocument document = UiDocument.json(UiContent.EMPTY, FIELD, false);
             UiDocumentView view = UiDocuments.open(document, UiDocuments.Options.of(null, Map.of()))) {
            List<UiInputGate.Block> blocks = UiInputGate.check(view.instance(), Locale.ENGLISH, Set.of());
            assertFalse(blocks.isEmpty());
            for (UiInputGate.Block b : blocks) {
                assertEquals("name", b.nodeId());
                assertFalse(b.reason().isEmpty());
            }
            Set<InputCapability> all = EnumSet.allOf(InputCapability.class);
            assertEquals(List.of(), UiInputGate.check(view.instance(), Locale.ENGLISH, all));
            assertEquals(blocks, UiInputGate.monitor(view.instance(), Set.of()).poll(Locale.ENGLISH));
        }
    }
}
