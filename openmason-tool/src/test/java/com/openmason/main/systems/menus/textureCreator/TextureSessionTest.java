package com.openmason.main.systems.menus.textureCreator;

import com.openmason.api.ServiceRegistry;
import com.openmason.engine.format.omt.OmtDocument;
import com.openmason.main.systems.mcp.TextureEditingService;
import com.openmason.main.systems.menus.preferences.PreferencesManager;
import com.openmason.main.systems.services.EditorServices;
import com.openmason.main.systems.threading.MainThreadExecutor;
import org.junit.jupiter.api.BeforeEach;
import org.junit.jupiter.api.Test;
import org.junit.jupiter.api.io.TempDir;

import java.nio.file.Path;
import java.util.List;

import static org.junit.jupiter.api.Assertions.assertArrayEquals;
import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertFalse;
import static org.junit.jupiter.api.Assertions.assertThrows;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/** The {@code tex_*} tools on the open textures, which have no window (#208). */
class TextureSessionTest {

    @TempDir
    Path tmp;

    private final TextureSession session = new TextureSession(PreferencesManager.getInstance(), null, () -> null);
    private TextureEditingService tools;

    @BeforeEach
    void wire() {
        MainThreadExecutor.bindToCurrentThread();
        ServiceRegistry services = new ServiceRegistry();
        services.put(TextureSession.class, session);
        tools = new TextureEditingService(new EditorServices(services));
    }

    @Test
    void toolsOpenPaintUndoSaveAndCloseWithoutAWindow() {
        assumeTrue(OmtDocument.isAvailable(), "native .omt codec unavailable");
        assertFalse(tools.getEditorStatus().windowVisible());

        var status = tools.openEditor(null, 8, 4);
        assertTrue(status.windowVisible());
        assertEquals(8, status.canvas().width());
        assertEquals("none", status.symmetry());

        tools.setSelection(new int[]{0, 0, 2, 2});
        assertEquals(4, tools.fillCanvas(255, 0, 0, 255).pixelsChanged(), "the selection bounds the fill");
        assertTrue(tools.undo());
        assertTrue(tools.redo());

        Path file = tmp.resolve("a.omt");
        assertThrows(RuntimeException.class, () -> tools.closeDocument(false), "unsaved");
        assertTrue(tools.saveProject(file.toString()));
        assertTrue(tools.closeDocument(false).documents().isEmpty());

        assertEquals(1, tools.loadProject(file.toString()).documents().size());
        assertEquals(1, tools.loadProject(file.toString()).documents().size(), "an open file is only brought forward");
        assertEquals(0xFFFF0000, tools.visibleComposite().argb()[1]);

        session.setOpen(false); // back to the project hub: the textures stay
        assertFalse(tools.getEditorStatus().windowVisible());
        assertEquals(1, tools.getEditorStatus().documents().size());
    }

    @Test
    void theToolsOfTheStripAreChosenByName() {
        var status = tools.getToolStatus();
        assertEquals(List.of("Grabber", "Move", "Pencil", "Eraser", "Fill", "Color Picker", "Line", "Shapes",
                "Rectangle Selection", "Selection Brush"), status.availableTools());
        assertEquals("Grabber", status.currentTool());

        status = tools.setTool(" pencil ", new int[]{1, 2, 3, 4});
        assertEquals("Pencil", status.currentTool());
        assertArrayEquals(new int[]{1, 2, 3, 4}, status.currentColor());
        assertThrows(RuntimeException.class, () -> tools.setTool("Knife", null));
    }

    @Test
    void aFaceNeedsAModelAndAResizeNeedsAFace() {
        assertThrows(RuntimeException.class, () -> tools.openEditor(0, null, null));
        assertFalse(session.getFaces().open(0), "no viewport");
        tools.openEditor(null, 4, 4);
        assertThrows(RuntimeException.class, () -> tools.resizeFaceTexture(8, 8));
        assertFalse(session.getFaces().resizeCurrentFace(8, 8));
    }
}
