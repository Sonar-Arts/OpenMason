package com.openmason.main.systems.scene;

import com.openmason.engine.rendering.viewer.scene.ModelInstance;
import com.openmason.main.systems.services.commands.ModelCommand;
import com.openmason.main.systems.services.commands.ModelCommandHistory;
import org.joml.Vector3f;

import java.util.ArrayList;
import java.util.List;

/**
 * Every edit of the open scene, in one place, so that selection, undo history and dirty flag stay consistent.
 *
 * <p>Every mutation is recorded in the scene's command history: placement, delete and duplicate as lifecycle entries, rename /
 * visibility / lock as property entries, transforms as transform entries.
 */
public class SceneActions {

    /** Offset applied to a duplicate so it is visibly beside the original, not inside it. */
    private static final float DUPLICATE_OFFSET = 1.0f;

    private final SceneService sceneService;
    private final SceneDocument document;
    private final SceneSelectionState selection;
    private final SceneLook look;
    private final ModelCommandHistory history;

    SceneActions(SceneService sceneService, SceneSelectionState selection, SceneLook look, ModelCommandHistory history) {
        this.sceneService = sceneService;
        this.document = sceneService.getDocument();
        this.selection = selection;
        this.look = look;
        this.history = history;
    }

    // -------------------------------------------------------------- queries

    /** Selected instances in scene order. */
    public List<ModelInstance> selected() {
        return selection.resolve(document.instances());
    }

    public ModelInstance primary() {
        String id = selection.primary();
        return id == null ? null : document.scene().byId(id);
    }

    // ------------------------------------------------------------ selection

    public void clearSelection() {
        selection.clear();
    }

    /** Replace the selection with one instance. */
    public void select(String instanceId) {
        selection.select(instanceId);
    }

    // ------------------------------------------------------------- mutations

    /** Place a model that has already been loaded into the document. */
    public ModelInstance place(SceneModelRef model, String name, float x, float y, float z) {
        ModelInstance instance = sceneService.placeInstance(model, name, x, y, z);
        history.pushCompleted(
                SceneInstanceLifecycleCommand.added(document, instance, "Place " + instance.name()));
        selection.select(instance.id());
        return instance;
    }

    public void duplicateSelected() {
        List<ModelInstance> targets = selected();
        if (targets.isEmpty()) {
            return;
        }
        List<ModelCommand> parts = new ArrayList<>();
        selection.clear();
        for (ModelInstance source : targets) {
            ModelInstance copy = document.duplicateInstance(source, DUPLICATE_OFFSET);
            parts.add(SceneInstanceLifecycleCommand.added(document, copy, "Duplicate " + source.name()));
            selection.toggle(copy.id());
        }
        pushCompleted(parts, parts.size() == 1 ? parts.get(0).getDescription() : "Duplicate Instances");
        markDirty();
    }

    public void deleteSelected() {
        List<ModelInstance> targets = selected();
        if (targets.isEmpty()) {
            return;
        }
        List<ModelCommand> parts = new ArrayList<>();
        for (ModelInstance instance : targets) {
            if (instance.isLocked()) {
                continue; // a locked instance is protected from deletion too
            }
            SceneInstanceLifecycleCommand removal =
                    SceneInstanceLifecycleCommand.removed(document, instance, "Delete " + instance.name());
            removal.execute();
            parts.add(removal);
            selection.remove(instance.id());
        }
        if (parts.isEmpty()) {
            return; // everything selected was locked — nothing changed
        }
        // Earlier entries for these instances stay: undoing the delete puts the same
        // objects (same ids) back, and those entries become meaningful again.
        pushCompleted(parts, parts.size() == 1 ? parts.get(0).getDescription() : "Delete Instances");
        markDirty();
    }

    public void rename(ModelInstance instance, String newName) {
        if (instance == null || newName == null) {
            return;
        }
        String trimmed = newName.trim();
        if (trimmed.isEmpty() || trimmed.equals(instance.name())) {
            return;
        }
        execute(new SceneInstancePropertyCommand(instance.id(), document.scene()::byId,
                SceneInstancePropertyCommand.Property.NAME, instance.name(), trimmed));
    }

    public void setVisible(ModelInstance instance, boolean visible) {
        if (instance == null || instance.isVisible() == visible) {
            return;
        }
        execute(new SceneInstancePropertyCommand(instance.id(), document.scene()::byId,
                SceneInstancePropertyCommand.Property.VISIBLE, instance.isVisible(), visible));
    }

    public void setLocked(ModelInstance instance, boolean locked) {
        if (instance == null || instance.isLocked() == locked) {
            return;
        }
        execute(new SceneInstancePropertyCommand(instance.id(), document.scene()::byId,
                SceneInstancePropertyCommand.Property.LOCKED, instance.isLocked(), locked));
    }

    /**
     * Record a transform edit that was applied live (inspector drag, MCP call) as one
     * undo entry, from the pose before the edit to the instance's pose now.
     */
    public void commitTransform(ModelInstance instance,
                                Vector3f oldPos, Vector3f oldRot, Vector3f oldScale,
                                String description) {
        if (instance == null) {
            return;
        }
        var t = instance.transform();
        Vector3f newPos = new Vector3f(t.getPositionX(), t.getPositionY(), t.getPositionZ());
        Vector3f newRot = new Vector3f(t.getRotationX(), t.getRotationY(), t.getRotationZ());
        Vector3f newScale = new Vector3f(t.getScaleX(), t.getScaleY(), t.getScaleZ());
        if (newPos.equals(oldPos, 1e-6f) && newRot.equals(oldRot, 1e-6f) && newScale.equals(oldScale, 1e-6f)) {
            return;
        }
        history.pushCompleted(new SceneInstanceTransformCommand(
                instance.id(), document.scene()::byId, description,
                oldPos, oldRot, oldScale, newPos, newRot, newScale));
        markDirty();
    }

    /** Set an instance's full transform as one undoable step. */
    public void setTransform(ModelInstance instance, Vector3f position, Vector3f rotation, Vector3f scale) {
        if (instance == null || instance.isLocked()) {
            return;
        }
        var t = instance.transform();
        Vector3f oldPos = new Vector3f(t.getPositionX(), t.getPositionY(), t.getPositionZ());
        Vector3f oldRot = new Vector3f(t.getRotationX(), t.getRotationY(), t.getRotationZ());
        Vector3f oldScale = new Vector3f(t.getScaleX(), t.getScaleY(), t.getScaleZ());
        if (position != null) t.setPosition(position.x, position.y, position.z);
        if (rotation != null) t.setRotation(rotation.x, rotation.y, rotation.z);
        if (scale != null) t.setScale(scale.x, scale.y, scale.z);
        commitTransform(instance, oldPos, oldRot, oldScale, "Transform " + instance.name());
    }

    // ---------------------------------------------------------------- camera

    /** Frame the selection, or the whole scene when nothing is selected. */
    public void focusSelected() {
        look.focusOn(selected());
    }

    public void frameAll() {
        look.focusOn(List.of());
    }

    // ------------------------------------------------------------------ undo

    public boolean canUndo() {
        return history.canUndo();
    }

    public boolean canRedo() {
        return history.canRedo();
    }

    public String undoDescription() {
        return history.getUndoDescription();
    }

    public String redoDescription() {
        return history.getRedoDescription();
    }

    /** Undo the last scene edit. */
    public void undo() {
        if (!canUndo()) {
            return;
        }
        history.undo();
        afterHistoryMove();
    }

    public void redo() {
        if (!canRedo()) {
            return;
        }
        history.redo();
        afterHistoryMove();
    }

    /** An undo may have removed or restored instances: drop stale ids. */
    private void afterHistoryMove() {
        dropStaleSelection();
        markDirty();
    }

    /** Ids that no longer resolve. */
    void dropStaleSelection() {
        for (String id : selection.selectedIds()) {
            if (document.scene().byId(id) == null) {
                selection.remove(id);
            }
        }
    }

    public void markDirty() {
        sceneService.markDirty();
    }

    private void execute(ModelCommand command) {
        history.executeCommand(command);
        markDirty();
    }

    private void pushCompleted(List<ModelCommand> parts, String description) {
        if (parts.size() == 1) {
            history.pushCompleted(parts.get(0));
        } else {
            history.pushCompleted(new SceneCompositeCommand(description, parts));
        }
    }
}
