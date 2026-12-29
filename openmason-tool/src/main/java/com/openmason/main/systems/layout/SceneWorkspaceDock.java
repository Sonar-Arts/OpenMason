package com.openmason.main.systems.layout;

import com.openmason.api.workspace.WorkspaceDock;
import com.openmason.api.workspace.WorkspaceLayout;
import imgui.ImGui;
import imgui.flag.ImGuiDockNodeFlags;


/**
 * The Scene workspace's contents: the model editor toolbar above a passthrough dockspace holding
 * Model Properties, the Model Editor, the Assistant and the Project Browser ({@link MainLayoutBuilder}).
 */
public final class SceneWorkspaceDock implements WorkspaceDock {

    /** Draws the workspace's centre views (the model viewport) for a frame. */
    @FunctionalInterface
    public interface Panels {
        void render(float deltaTime);
    }

    private final MainLayoutBuilder layoutBuilder = new MainLayoutBuilder();
    private final Runnable toolbar;
    private Panels panels;

    /**
     * @param toolbar the model editor toolbar, drawn above the dockspace
     */
    public SceneWorkspaceDock(Runnable toolbar) {
        this.toolbar = toolbar;
    }

    /** The centre views, drawn while the workspace shows (wired once they exist). */
    public void setPanels(Panels panels) {
        this.panels = panels;
    }

    @Override
    public void buildDefaultLayout(int dockspaceId, float width, float height) {
        layoutBuilder.build(dockspaceId, width, height);
    }

    @Override
    public java.util.List<String> panelWindows() {
        return MainLayoutBuilder.PANEL_WINDOWS;
    }

    @Override
    public void renderHeader() {
        if (toolbar != null) {
            toolbar.run();
        }
    }

    @Override
    public void submitBody(int dockspaceId, float width, float height, WorkspaceLayout layout) {
        ImGui.dockSpace(dockspaceId, 0.0f, 0.0f, ImGuiDockNodeFlags.PassthruCentralNode);
        layout.applyIfNeeded(dockspaceId, width, height);
    }

    @Override
    public void renderPanels(float deltaTime, boolean shown) {
        if (shown && panels != null) {
            panels.render(deltaTime);
        }
    }
}
