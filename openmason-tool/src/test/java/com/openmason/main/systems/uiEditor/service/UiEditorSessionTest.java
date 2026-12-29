package com.openmason.main.systems.uiEditor.service;

import com.openmason.engine.format.omui.OmuiReader;
import com.openmason.main.systems.uiEditor.document.UiEditorDocument;
import com.openmason.main.systems.uiEditor.view.DocumentViewState;
import org.junit.jupiter.api.Tag;
import org.junit.jupiter.api.Test;
import org.junit.jupiter.api.io.TempDir;

import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.attribute.FileTime;
import java.util.Map;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertFalse;
import static org.junit.jupiter.api.Assertions.assertTrue;

/** Save Project saves the UI documents and how they were looked at with them. */
@Tag("integration")
class UiEditorSessionTest {

    @TempDir
    Path project;

    private String workspaceJson(Path file) throws Exception {
        return new String(OmuiReader.read(file).archive().editor().get("editor/workspace.json").toArray(),
            StandardCharsets.UTF_8);
    }

    @Test
    void projectSaveWritesEditedDocumentsAndTheViewOfCleanOnes() throws Exception {
        UiEditorSession w = new UiEditorSession(() -> project);
        UiEditorDocument doc = w.service().create(UiDocumentTemplates.MENU_SCREEN, "test:ui/screens/a", "A");
        assertTrue(w.saveAllInPlace().isEmpty(), "a new document saves at its convention path");
        assertFalse(doc.isDirty());

        DocumentViewState v = w.context().view(doc);
        v.frameWidth = 1280;
        v.frameHeight = 720;
        v.transform.set(2f, 40f, 50f);
        assertFalse(doc.isDirty(), "zoom and frame size are view state, not edits");
        assertTrue(w.service().editorStampsChanged(doc));

        assertTrue(w.saveAllInPlace().isEmpty());
        String json = workspaceJson(doc.file());
        assertTrue(json.contains("1280") && json.contains("720"), json);
        assertFalse(w.service().editorStampsChanged(doc), "the file now holds the view");

        UiEditorSession reopened = new UiEditorSession(() -> project);
        UiEditorDocument back = reopened.service().open(doc.file()).document();
        DocumentViewState rv = reopened.context().view(back);
        assertEquals(1280, rv.frameWidth);
        assertEquals(2f, rv.transform.zoom(), 1e-3);
    }

    @Test
    void untouchedDocumentsAreNotRewritten() throws Exception {
        UiEditorSession w = new UiEditorSession(() -> project);
        UiEditorDocument doc = w.service().create(UiDocumentTemplates.BUTTON_COMPONENT, "test:ui/components/b", "B");
        assertTrue(w.saveAllInPlace().isEmpty());
        FileTime old = FileTime.fromMillis(1_000_000L);
        Files.setLastModifiedTime(doc.file(), old);
        assertTrue(w.saveAllInPlace().isEmpty());
        assertEquals(old, Files.getLastModifiedTime(doc.file()), "nothing changed, so nothing is written");
    }

    @Test
    void theCanvasSettingsOfTheProjectComeBackAsTheyWere() {
        UiEditorSession w = new UiEditorSession(() -> project);
        Map<String, String> recorded = Map.of("gridStep", "16", "snapGrid", "true", "of another version", "x");
        w.restore(java.util.List.of(), null, recorded);
        assertEquals(recorded, w.settings());
        w.discardAll();
        assertTrue(w.settings().isEmpty(), "they belong to their project");
    }
}
