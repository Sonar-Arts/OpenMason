package com.openmason.main.systems.scene;

import com.openmason.engine.rendering.viewer.scene.ModelCache;
import com.openmason.engine.rendering.viewer.scene.ModelSource;
import com.openmason.main.systems.services.commands.ModelCommandHistory;


/**
 * The open scene without a window: its document, selection, history and edits. The {@code scene_*} tools work on it (until
 * OpenMason #9) and projects record it; the scene viewer itself is the C++ editor's (#207).
 */
public final class SceneSession {

    private final ModelCache modelCache;
    private final SceneService sceneService;
    private final SceneSelectionState selection = new SceneSelectionState();
    private final SceneLook look;
    private final SceneActions actions;

    /**
     * @param models   loads what is placed
     * @param disposer frees it
     */
    public SceneSession(ModelSource models, ModelCache.Disposer disposer) {
        modelCache = new ModelCache(models, disposer);
        sceneService = new SceneService(modelCache);
        look = new SceneLook(sceneService.getDocument(), selection);
        ModelCommandHistory history = new ModelCommandHistory();
        actions = new SceneActions(sceneService, selection, look, history);
        sceneService.setViewStateBridge(look::captureCameraState, look::captureViewportState,
                look::applyCameraState, look::applyViewportState);
        // Another scene: what is selected and what can be undone are the previous one's.
        sceneService.setOnSceneChanged(actions::dropStaleSelection);
        sceneService.setOnSceneReplaced(history::clear);
        sceneService.newScene("Untitled Scene");
    }

    public SceneService getSceneService() { return sceneService; }
    public SceneDocument getDocument() { return sceneService.getDocument(); }
    public SceneSelectionState getSelection() { return selection; }
    public SceneActions getActions() { return actions; }
    SceneLook look() { return look; }

    public void dispose() {
        modelCache.close();
    }
}
