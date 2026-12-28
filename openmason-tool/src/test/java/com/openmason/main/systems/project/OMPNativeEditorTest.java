package com.openmason.main.systems.project;

import org.junit.jupiter.api.Tag;
import org.junit.jupiter.api.Test;
import org.junit.jupiter.api.io.TempDir;

import java.nio.file.Files;
import java.nio.file.Path;
import java.util.List;
import java.util.Map;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertNotNull;
import static org.junit.jupiter.api.Assertions.assertTrue;

/**
 * A project the C++ editor (cenda/apps/editor) saved: this editor understands all of it and writes it back byte for byte. The
 * same file is what ctest {@code editor_core} expects the C++ editor to write; {@code session.omp} is the other direction.
 */
@Tag("regression")
class OMPNativeEditorTest {

    private static final Path FIXTURES = Path.of("../openmason-engine/cenda/tests/fixtures/editor");

    @TempDir
    Path folder;

    @Test
    void aProjectOfTheNativeEditorKeepsItsSession() throws Exception {
        OMPFormat.Document project = new OMPDeserializer().load(FIXTURES.resolve("native_session.omp").toString());
        assertNotNull(project);
        assertEquals("stonebreak", project.target().id());
        assertEquals("Models/Fence.omo", project.model().modelFilePath());
        assertEquals("Scenes/yard.omsc", project.scene().sceneFilePath());
        assertEquals(new OMPFormat.UiEditorReference("TEXTURE", List.of("UI/a.omui", "UI/b.omui"), "UI/a.omui", List.of("UI"),
                Map.of("gridStep", "16", "snapGrid", "true")), project.uiEditor());
        assertTrue(project.viewport().gridSnappingEnabled());
        assertEquals(0.125f, project.viewport().gridSnappingIncrement());
    }

    @Test
    void eitherEditorWritesTheOthersProjectBackUnchanged() throws Exception {
        for (String name : List.of("native_session.omp", "session.omp")) {
            Path copy = folder.resolve(name);
            OMPFormat.Document project = new OMPDeserializer().load(FIXTURES.resolve(name).toString());
            // A project from before targets is written with the one it resolves to; the format alone keeps it out.
            assertTrue(new OMPSerializer().save(project, copy.toString()));
            assertEquals(Files.readString(FIXTURES.resolve(name)), Files.readString(copy), name);
        }
    }
}
