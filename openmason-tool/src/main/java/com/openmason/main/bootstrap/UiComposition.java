package com.openmason.main.bootstrap;

import com.openmason.main.omConfig;
import com.openmason.main.systems.MainImGuiInterface;
import com.openmason.main.systems.menus.mainHub.ProjectHubScreen;
import com.openmason.main.systems.menus.mainHub.model.ProjectTemplate;
import com.openmason.main.systems.menus.mainHub.model.RecentProject;
import com.openmason.main.systems.menus.preferences.PreferencesManager;
import com.openmason.main.systems.project.OMPFormat;
import com.openmason.main.systems.themes.core.ThemeManager;
import com.openmason.main.systems.viewport.ViewportImGuiInterface;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

/**
 * Builds the tool's UI object graph (theme, hub, editor shell, viewports) and wires the callbacks between them. The application shell
 * supplies the few lifecycle hooks the graph needs through {@link Host}; the composed
 * components are exposed through getters and are populated progressively, so a partially
 * composed graph can still be disposed after a failure.
 */
public final class UiComposition {

    private static final Logger logger = LoggerFactory.getLogger(UiComposition.class);

    /** Lifecycle hooks the application shell provides to the composed UI graph. */
    public interface Host {
        /** Project Hub "create" transition (name + directory + template, null when blank). */
        void createNewProjectFile(String name, String directory, ProjectTemplate template, String targetId);

        /** Project Hub "open recent" transition. */
        void openRecentProject(RecentProject project);


        /** Leave any tool and return to the Project Hub. */
        void transitionToHomeScreen();

        /** Exit the application (after any unsaved-changes handling already ran). */
        void requestExit();
    }

    private final omConfig omConfig;
    private final long window;
    private final Host host;
    private final com.openmason.main.plugins.EditorRegistries registries;

    private ThemeManager themeManager;
    private ProjectHubScreen projectHubScreen;
    private MainImGuiInterface mainInterface;
    private ViewportImGuiInterface viewportInterface;
    /** What the project recorded of the C++ editor's scene and UI documents, kept for the next save. */
    private OMPFormat.SceneReference recordedScene;
    private OMPFormat.UiEditorReference recordedUi;
    private final com.openmason.main.systems.layout.WorkspaceState workspaceState;
    private com.openmason.main.systems.layout.WorkspaceLayouts workspaceLayouts;

    public UiComposition(omConfig omConfig, long window, Host host,
                         com.openmason.main.plugins.EditorRegistries registries) {
        this.omConfig = omConfig;
        this.window = window;
        this.host = host;
        this.registries = registries;
        this.workspaceState = new com.openmason.main.systems.layout.WorkspaceState(registries.workspaces());
    }

    public ThemeManager themeManager() { return themeManager; }
    public ProjectHubScreen projectHubScreen() { return projectHubScreen; }
    public MainImGuiInterface mainInterface() { return mainInterface; }
    public ViewportImGuiInterface viewportInterface() { return viewportInterface; }
    public com.openmason.main.systems.layout.WorkspaceState workspaceState() { return workspaceState; }
    public com.openmason.main.systems.layout.WorkspaceLayouts workspaceLayouts() { return workspaceLayouts; }

    /**
     * Initialize UI components and wire up callbacks.
     */
    public void compose() {
        try {
            themeManager = new ThemeManager();
            themeManager.initializeForImGui();

            projectHubScreen = new ProjectHubScreen(themeManager, omConfig);
            // Templates and themes are plugin contributions (#379).
            projectHubScreen.getTemplateService().setSource(registries.templates()::all);
            // Game targets (#380): export dialogs, the asset catalog and the write sandbox read them here.
            com.openmason.main.systems.target.GameTargets.shared().setSource(registries.gameTargets()::all);
            registries.themes().addListener(new com.openmason.api.Contributions.Listener<>() {
                @Override
                public void added(com.openmason.main.systems.themes.core.ThemeDefinition theme) {
                    themeManager.registerPluginTheme(theme,
                            registries.themes().ownerOf(theme.getId()).orElse("?"));
                }

                @Override
                public void removed(com.openmason.main.systems.themes.core.ThemeDefinition theme) {
                    themeManager.unregisterPluginTheme(theme.getId());
                }
            });

            // Each workspace's default dock layout is versioned per workspace id.
            workspaceLayouts = new com.openmason.main.systems.layout.WorkspaceLayouts(
                    new com.openmason.main.systems.layout.ConfigLayoutVersionStore(omConfig));
            mainInterface = new MainImGuiInterface(themeManager, registries, workspaceState, workspaceLayouts);
            registries.services().put(com.openmason.main.systems.layout.WorkspaceLayouts.class, workspaceLayouts);
            registries.services().put(ProjectHubScreen.class, projectHubScreen);

            projectHubScreen.setTransitionCallbacks(host::createNewProjectFile, host::openRecentProject);
            projectHubScreen.setFolderPicker(onChosen ->
                    mainInterface.getFileDialogService().showPickFolderDialog(onChosen::accept));
            projectHubScreen.setOnPreferencesClicked(mainInterface.getShowPreferencesCallback());

            // Wire recent projects service from hub into main interface for project tracking
            mainInterface.setRecentProjectsService(projectHubScreen.getRecentProjectsService());


            viewportInterface = new ViewportImGuiInterface(themeManager, new PreferencesManager());
            viewportInterface.setViewport3D(mainInterface.getViewport3D());
            mainInterface.registerModelFileKeybinds(
                    com.openmason.main.systems.keybinds.KeybindRegistry.getInstance());

            // Scenes and UI documents are the C++ editor's (#207, #210); what a project recorded of them comes back as it was.
            mainInterface.setOnProjectSessionReset(() -> {
                recordedScene = null;
                recordedUi = null;
            });
            mainInterface.setSceneSessionHooks(
                    () -> recordedScene != null ? recordedScene : new OMPFormat.SceneReference(null, null),
                    ref -> recordedScene = ref);
            registries.services().put(ViewportImGuiInterface.class, viewportInterface);

            wireRecordedUi();
            wireScenePanels();
            // The workspaces themselves are registered by the built-in plugins;
            // custom keybinds load once every plugin registered its commands (mainOpenMason).

            wireCallbacks();
            setWindowHandles();
        } catch (Exception e) {
            logger.error("Failed to initialize UI interfaces", e);
            throw new RuntimeException("UI initialization failed", e);
        }
    }

    /** The project file's uiEditor node: this window's workspace, and the C++ editor's documents as they were recorded. */
    private void wireRecordedUi() {
        var workspaces = workspaceState;
        mainInterface.setUiEditorSessionHooks(
                () -> new OMPFormat.UiEditorReference(workspaces.current(),
                        recordedUi != null ? recordedUi.documents() : java.util.List.of(),
                        recordedUi != null ? recordedUi.activeDocument() : null,
                        java.util.List.copyOf(workspaces.detached()),
                        recordedUi != null ? recordedUi.settings() : null),
                ref -> {
                    recordedUi = ref;
                    if (ref == null) {
                        // A pre-1.3 project: Scene, as it always opened.
                        workspaces.restore(com.openmason.main.systems.layout.BuiltinWorkspaces.MODELING, java.util.List.of());
                        return;
                    }
                    workspaces.restore(workspaces.resolve(ref.workspace()),
                            ref.detached().stream().map(workspaces::find)
                                    .filter(java.util.Objects::nonNull).toList());
                });
        // Switching workspace changes what the .omp records.
        workspaceState.addListener(w -> mainInterface.notifyUiEditorSessionChanged());
    }

    /** The Scene workspace's centre view, the model editor viewport, drawn while the workspace shows. */
    private void wireScenePanels() {
        mainInterface.getSceneWorkspaceDock().setPanels(deltaTime -> renderSafely("Viewport", () -> {
            viewportInterface.render();
            viewportInterface.update(deltaTime);
        }));
    }

    private static void renderSafely(String name, Runnable render) {
        try {
            render.run();
        } catch (Exception e) {
            logger.error("Error rendering {}", name, e);
        }
    }

    private void wireCallbacks() {
        mainInterface.setBackToHomeCallback(host::transitionToHomeScreen);
        mainInterface.setExitCallback(host::requestExit);
    }

    private void setWindowHandles() {
        if (window == 0L) {
            throw new IllegalStateException("Window not created");
        }
        viewportInterface.setWindowHandle(window);
    }
}
