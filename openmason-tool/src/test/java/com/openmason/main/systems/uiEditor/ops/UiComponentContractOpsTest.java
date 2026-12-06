package com.openmason.main.systems.uiEditor.ops;

import com.fasterxml.jackson.databind.ObjectMapper;
import com.openmason.engine.format.omui.OmuiArchive;
import com.openmason.engine.format.omui.OmuiReader;
import com.openmason.engine.format.omui.OmuiWriter;
import com.openmason.engine.format.omui.UiDocument;
import com.openmason.engine.format.omui.UiValue;
import com.openmason.engine.format.omui.ValueType;
import com.openmason.main.systems.uiEditor.command.UiHistory;
import com.openmason.main.systems.uiEditor.document.UiEditorDocument;
import com.openmason.main.systems.uiEditor.service.UiDocumentTemplates;
import org.junit.jupiter.api.BeforeEach;
import org.junit.jupiter.api.Test;

import java.util.List;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertFalse;
import static org.junit.jupiter.api.Assertions.assertNull;
import static org.junit.jupiter.api.Assertions.assertThrows;
import static org.junit.jupiter.api.Assertions.assertTrue;

/**
 * The component-contract ops of {@code ui_ops}: an agent declares what a component's instances may
 * set (parameters), hear (events) and fill (slots), as one undo step that saves and reloads.
 */
class UiComponentContractOpsTest {

    private static final ObjectMapper MAPPER = new ObjectMapper();

    private UiEditorDocument doc;

    @BeforeEach
    void open() {
        OmuiArchive a = UiHistory.withRequiredFeatures(
            UiDocumentTemplates.BLANK_COMPONENT.create("test:ui/components/toggle", "Toggle"));
        doc = new UiEditorDocument(a, null, UiEditorDocument.Origin.NEW, null);
    }

    private boolean run(String json) throws Exception {
        return doc.execute(UiOpBatch.parse(MAPPER.readTree(json)).command(UiOpBatch.Components.NONE));
    }

    private UiDocument.ComponentDef contract() {
        return doc.archive().document().component();
    }

    private List<String> params() {
        return contract().params().stream().map(UiDocument.Param::name).toList();
    }

    @Test
    void parametersEventsAndSlotsAreDeclaredInOneStep() throws Exception {
        assertTrue(run("""
            [{"op":"create","type":"Box","id":"body"},
             {"op":"create","parent":"body","type":"Label","id":"label",
              "bindings":[{"target":"prop:text","path":".label"}]},
             {"op":"set_component_param","name":"label","type":"string","default":"Toggle"},
             {"op":"set_component_param","name":"on","type":"bool","default":false},
             {"op":"set_component_param","name":"fraction","type":"number"},
             {"op":"set_component_event","name":"chosen","args":[{"name":"index","type":"int"}]},
             {"op":"set_component_slot","name":"content","host":"body"}]"""), doc.lastMessage());
        assertEquals(List.of("label", "on", "fraction"), params());
        UiDocument.Param on = contract().params().get(1);
        assertEquals(ValueType.BOOL, on.type());
        assertEquals(UiValue.of(false), on.defaultValue());
        assertNull(contract().params().get(2).defaultValue(), "no default given");
        assertEquals("index", contract().events().getFirst().args().getFirst().name());
        assertEquals("body", contract().slots().getFirst().host());
        assertEquals(1, doc.history().undoLabels().size(), "one batch, one undo step");

        OmuiArchive back = OmuiReader.read(OmuiWriter.write(doc.archive())).archive();
        assertEquals(contract(), back.document().component(), "the contract saves and reloads");

        // the tree shows it on the root
        var tree = UiInspector.tree(doc.archive(), null, false);
        assertEquals("on", tree.get("contract").get("params").get(1).get("name").asText());
        assertEquals("bool", tree.get("contract").get("params").get(1).get("type").asText());
        assertEquals("content", tree.get("contract").get("slots").get(0).get("name").asText());
    }

    @Test
    void aParameterIsRedefinedInPlaceMovedAndRemoved() throws Exception {
        assertTrue(run("""
            [{"op":"set_component_param","name":"a","type":"string"},
             {"op":"set_component_param","name":"b","type":"int","default":1},
             {"op":"set_component_param","name":"c","type":"bool"}]"""));
        assertTrue(run("[{\"op\":\"set_component_param\",\"name\":\"b\",\"type\":\"number\",\"default\":0.5}]"));
        assertEquals(List.of("a", "b", "c"), params(), "redefined where it was");
        assertEquals(ValueType.NUMBER, contract().params().get(1).type());

        assertTrue(run("[{\"op\":\"set_component_param\",\"name\":\"c\",\"type\":\"bool\",\"index\":0}]"));
        assertEquals(List.of("c", "a", "b"), params(), "index moves it");

        assertTrue(run("[{\"op\":\"remove_component_param\",\"name\":\"a\"}]"));
        assertEquals(List.of("c", "b"), params());
        assertTrue(doc.undo());
        assertEquals(List.of("c", "a", "b"), params(), "undo brings it back");
    }

    @Test
    void mistakesTeachAndChangeNothing() throws Exception {
        UiOpException type = assertThrows(UiOpException.class, () -> UiOpBatch.parse(MAPPER.readTree(
            "[{\"op\":\"set_component_param\",\"name\":\"on\",\"type\":\"boolean\"}]")));
        assertTrue(type.getMessage().contains("bool, int, number"), type.getMessage());

        assertFalse(run("[{\"op\":\"set_component_param\",\"name\":\"on\",\"type\":\"bool\",\"default\":\"yes\"}]"));
        assertTrue(doc.lastMessage().contains("is not a bool"), doc.lastMessage());

        assertFalse(run("[{\"op\":\"set_component_param\",\"name\":\"9lives\",\"type\":\"int\"}]"));
        assertTrue(doc.lastMessage().contains("not a valid parameter name"), doc.lastMessage());

        assertFalse(run("[{\"op\":\"remove_component_param\",\"name\":\"ghost\"}]"));
        assertTrue(doc.lastMessage().contains("no parameter 'ghost'"), doc.lastMessage());

        assertFalse(run("[{\"op\":\"set_component_slot\",\"name\":\"content\",\"host\":\"nowhere\"}]"));
        assertNull(contract() == null ? null : contract().slots().isEmpty() ? null : contract().slots().getFirst());
    }

    @Test
    void aScreenHasNoContract() throws Exception {
        OmuiArchive screen = UiHistory.withRequiredFeatures(
            UiDocumentTemplates.BLANK_SCREEN.create("test:ui/screens/s", "S"));
        UiEditorDocument s = new UiEditorDocument(screen, null, UiEditorDocument.Origin.NEW, null);
        assertFalse(s.execute(UiOpBatch.parse(MAPPER.readTree(
            "[{\"op\":\"set_component_param\",\"name\":\"label\",\"type\":\"string\"}]"))
            .command(UiOpBatch.Components.NONE)));
        assertTrue(s.lastMessage().contains("Only a component document"), s.lastMessage());
    }
}
