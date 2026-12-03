package com.openmason.main.systems.services;

import com.openmason.main.systems.stateHandling.ModelState;
import org.junit.jupiter.api.Test;
import org.junit.jupiter.api.io.TempDir;

import java.nio.file.Files;
import java.nio.file.Path;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertFalse;
import static org.junit.jupiter.api.Assertions.assertNotNull;
import static org.junit.jupiter.api.Assertions.assertNull;
import static org.junit.jupiter.api.Assertions.assertTrue;

/** Headless (no viewport, no dialogs) save/open routing of the model service. */
class ModelOperationServiceTest {

    @TempDir
    Path tmp;

    private static ModelOperationService headless(ModelState state) {
        return new ModelOperationService(state, new StatusService(), null);
    }

    @Test
    void saveModelToPathWritesAndAdoptsThePath() throws Exception {
        ModelState state = new ModelState();
        ModelOperationService ops = headless(state);
        ops.newModel();
        assertTrue(state.hasUnsavedChanges());
        assertFalse(state.hasOMOFile());

        Path target = tmp.resolve("cube.omo");
        assertTrue(ops.saveModelToPath(target.toString()));
        assertTrue(Files.size(target) > 0);
        assertFalse(state.hasUnsavedChanges());
        assertEquals(target.toString(), state.getCurrentOMOFilePath());
        assertEquals(ModelState.ModelSource.OMO_FILE, state.getModelSource());
    }

    @Test
    void importedAssetCopyForgetsItsTempPathSoSaveReroutesToSaveAs() throws Exception {
        // Produce real .omo bytes from a blank cube.
        ModelState seedState = new ModelState();
        ModelOperationService seed = headless(seedState);
        seed.newModel();
        Path seedFile = tmp.resolve("seed.omo");
        assertTrue(seed.saveModelToPath(seedFile.toString()));
        byte[] bytes = Files.readAllBytes(seedFile);

        ModelState state = new ModelState();
        ModelOperationService ops = headless(state);
        var result = ops.openExtractedAssetModel(bytes, "Seed copy", "stonebreak:seed");
        assertTrue(result.opened(), result.message());

        assertEquals(ModelState.ModelSource.IMPORTED_ASSET, state.getModelSource());
        assertFalse(state.hasOMOFile(), "an extracted copy has no backing .omo");
        assertTrue(state.hasUnsavedChanges());
        assertNotNull(ops.getCurrentEditableModel());
        assertNull(ops.getCurrentEditableModel().getFilePath(),
                "the staging temp path must not survive — it is deleted right after the load");

        // Save must NOT write anywhere (no dialog service → Save As is a no-op here).
        ops.saveModel();
        assertFalse(state.hasOMOFile());
        assertTrue(state.hasUnsavedChanges());
    }

    @Test
    void theDefaultModelIsAWorkingSurfaceNotADocumentUntilEdited() throws Exception {
        // a UI-only project saved with the startup model used to force a Save As for a blank model.omo (2026-12-03)
        ModelState state = new ModelState();
        ModelOperationService ops = headless(state);
        ops.newDefaultModel();
        assertTrue(state.isModelLoaded(), "still a working surface");
        assertFalse(state.hasUnsavedChanges(), "nothing to lose: no unsaved-changes prompt");
        assertTrue(ops.isPristineDefault(), "project saves skip it");

        state.setUnsavedChanges(true); // any edit the viewport reports (history, skin, bones, attachments)
        assertFalse(ops.isPristineDefault(), "an edited default is an ordinary new model");

        ops.newDefaultModel();
        ops.getCurrentEditableModel().setName("Edited"); // an edit only the model itself records
        assertFalse(ops.isPristineDefault());

        ops.newDefaultModel();
        assertTrue(ops.saveModelToPath(tmp.resolve("kept.omo").toString()));
        assertFalse(ops.isPristineDefault(), "once it has a file it is the file's");

        ops.newModel(); // File > New Model: the author asked for a document
        assertTrue(state.hasUnsavedChanges());
        assertFalse(ops.isPristineDefault());
    }

    @Test
    void saveWithoutPathIsRefused() {
        ModelState state = new ModelState();
        ModelOperationService ops = headless(state);
        ops.newModel();
        assertFalse(ops.saveModelToPath(null));
        assertFalse(ops.saveModelToPath(" "));
        assertFalse(headless(new ModelState()).saveModelToPath(tmp.resolve("none.omo").toString()),
                "no model loaded → nothing to save");
    }

    @Test
    void aSavedMappingForAFaceTheRestoredPartsLackIsSkippedNotThrown() {
        // An .omo saved after part deletions carried mappings for faces that no longer existed; on load the restored
        // parts have no id for them. The lookup used to sit in an int/Integer conditional, which unboxed the null and
        // threw NullPointerException out of the whole load (user 2026-11-29) instead of skipping the entry.
        java.util.Map<Integer, Integer> restored = java.util.Map.of(0, 0, 1, 1, 2, 5);
        assertEquals(5, ModelOperationService.restoredFaceId(restored, 2));
        assertNull(ModelOperationService.restoredFaceId(restored, 9000), "unknown face: skipped");
        assertEquals(9000, ModelOperationService.restoredFaceId(null, 9000), "single-part load keeps the saved id");
    }
}
