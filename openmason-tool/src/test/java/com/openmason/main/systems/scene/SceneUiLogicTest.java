package com.openmason.main.systems.scene;

import com.openmason.engine.modeling.ModelBounds;
import com.openmason.engine.rendering.viewer.scene.ModelHandle;
import com.openmason.engine.rendering.viewer.scene.ModelInstance;
import com.openmason.engine.rendering.viewer.scene.ModelScene;
import com.openmason.main.systems.layout.LayoutRebuildDecision;
import org.joml.Vector3f;
import org.junit.jupiter.api.DisplayName;
import org.junit.jupiter.api.Test;

import java.util.List;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertFalse;
import static org.junit.jupiter.api.Assertions.assertNull;
import static org.junit.jupiter.api.Assertions.assertTrue;

/**
 * Scene Viewer UI logic that can be pinned without a UI: selection semantics, the layout
 * migration matrix, tab resolution, and drop placement.
 */
class SceneUiLogicTest {

    // ------------------------------------------------------------ selection

    private static ModelScene sceneOf(int count) {
        ModelBounds bounds = new ModelBounds(new Vector3f(-0.5f, -0.5f, -0.5f),
                new Vector3f(0.5f, 0.5f, 0.5f), new Vector3f(), new Vector3f(1, 1, 1));
        ModelHandle handle = new ModelHandle("cube", null, "cube", null, new int[0], bounds);
        ModelScene scene = new ModelScene();
        for (int i = 0; i < count; i++) {
            scene.add(handle, "i" + i);
        }
        return scene;
    }

    @Test
    @DisplayName("a plain click replaces the selection")
    void plainClickReplaces() {
        List<ModelInstance> all = sceneOf(3).instances();
        SceneSelectionState selection = new SceneSelectionState();

        selection.select(all.get(0).id());
        selection.select(all.get(2).id());

        assertEquals(1, selection.size());
        assertTrue(selection.isSelected(all.get(2).id()));
        assertEquals(all.get(2).id(), selection.primary());
    }

    @Test
    @DisplayName("ctrl-click toggles one entry without disturbing the rest")
    void ctrlClickToggles() {
        List<ModelInstance> all = sceneOf(3).instances();
        SceneSelectionState selection = new SceneSelectionState();

        selection.select(all.get(0).id());
        selection.toggle(all.get(1).id());
        assertEquals(2, selection.size());

        selection.toggle(all.get(1).id());
        assertEquals(1, selection.size());
        assertTrue(selection.isSelected(all.get(0).id()));
    }

    @Test
    @DisplayName("shift-click selects the inclusive range in scene order, in either direction")
    void shiftClickSelectsRange() {
        List<ModelInstance> all = sceneOf(5).instances();
        SceneSelectionState selection = new SceneSelectionState();

        selection.select(all.get(1).id());
        selection.selectRangeTo(all.get(3).id(), all);
        assertEquals(3, selection.size());
        assertTrue(selection.isSelected(all.get(2).id()));
        assertFalse(selection.isSelected(all.get(4).id()));

        // Anchor stays at index 1, so shrinking back works from the same end.
        selection.selectRangeTo(all.get(0).id(), all);
        assertEquals(2, selection.size());
        assertTrue(selection.isSelected(all.get(0).id()));
        assertFalse(selection.isSelected(all.get(3).id()));
    }

    @Test
    @DisplayName("shift-click with no anchor behaves as a plain click")
    void shiftClickWithoutAnchor() {
        List<ModelInstance> all = sceneOf(3).instances();
        SceneSelectionState selection = new SceneSelectionState();

        selection.selectRangeTo(all.get(2).id(), all);

        assertEquals(1, selection.size());
        assertTrue(selection.isSelected(all.get(2).id()));
    }

    @Test
    @DisplayName("removing the selected primary re-picks another")
    void removingPrimaryRepicks() {
        List<ModelInstance> all = sceneOf(3).instances();
        SceneSelectionState selection = new SceneSelectionState();

        selection.select(all.get(0).id());
        selection.toggle(all.get(1).id());
        selection.remove(all.get(0).id());

        assertEquals(1, selection.size());
        assertEquals(all.get(1).id(), selection.primary());

        selection.clear();
        assertTrue(selection.isEmpty());
        assertNull(selection.primary());
    }

    @Test
    @DisplayName("resolve returns the selected instances in scene order")
    void resolveKeepsSceneOrder() {
        List<ModelInstance> all = sceneOf(4).instances();
        SceneSelectionState selection = new SceneSelectionState();

        selection.select(all.get(3).id());
        selection.toggle(all.get(1).id());

        List<ModelInstance> resolved = selection.resolve(all);

        assertEquals(List.of(all.get(1), all.get(3)), resolved);
    }

    // --------------------------------------------------------------- layout

    @Test
    @DisplayName("the layout rebuild matrix: exactly one forced rebuild per upgrade")
    void layoutRebuildMatrix() {
        int current = 2;

        // Brand new install: nothing saved.
        assertTrue(LayoutRebuildDecision.shouldRebuild(false, 0, current, false));
        // Pre-rename user: saved layout, never versioned.
        assertTrue(LayoutRebuildDecision.shouldRebuild(true, 0, current, false));
        // Already migrated to v1: needs the Scene Viewer slot, so rebuild once.
        assertTrue(LayoutRebuildDecision.shouldRebuild(true, 1, current, false));
        // Already on the current version: leave the user's arrangement alone.
        assertFalse(LayoutRebuildDecision.shouldRebuild(true, current, current, false));
        // Explicit reset always wins.
        assertTrue(LayoutRebuildDecision.shouldRebuild(true, current, current, true));
    }
}
