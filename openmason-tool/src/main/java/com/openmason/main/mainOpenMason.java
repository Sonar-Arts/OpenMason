package com.openmason.main;

import com.openmason.main.bootstrap.UiComposition;
import com.openmason.main.platform.AppWindow;
import com.openmason.main.platform.ImGuiBackend;
import com.openmason.main.platform.WindowsTaskbarIdentity;
import com.openmason.main.systems.threading.MainThreadExecutor;
import imgui.ImGui;
import com.openmason.main.systems.MainImGuiInterface;
import com.openmason.main.systems.viewport.ViewportImGuiInterface;
import com.openmason.main.systems.menus.mainHub.ProjectHubScreen;
import com.openmason.main.systems.menus.mainHub.model.ProjectTemplate;
import com.openmason.main.systems.menus.mainHub.model.RecentProject;
import com.openmason.main.systems.project.TemplateScaffolder;
import com.openmason.main.systems.themes.core.ThemeManager;
import com.openmason.main.systems.skija.SkijaContext;
import com.openmason.main.systems.skija.SkijaTestPanel;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import static org.lwjgl.glfw.GLFW.*;
import static org.lwjgl.opengl.GL11.*;
import static org.lwjgl.system.MemoryUtil.NULL;

/**
 * Main ImGui application for OpenMason tool.
 * Thin lifecycle orchestrator: init → main loop → shutdown sequencing. Windowing and
 * platform policy live in {@code com.openmason.main.platform}; the UI object graph is
 * built by {@link UiComposition}.
 */
public class mainOpenMason {

    private static final Logger logger = LoggerFactory.getLogger(mainOpenMason.class);

    // Core components
    private AppWindow appWindow;
    private final ImGuiBackend imGuiBackend = new ImGuiBackend();
    private omConfig omConfig;
    private omLifecycle omLifecycle;

    // UI components
    private ThemeManager themeManager;
    private ProjectHubScreen projectHubScreen;
    private MainImGuiInterface mainInterface;
    private ViewportImGuiInterface viewportInterface;
    /** Every contribution list + the shared services; filled by the plugins (#379). */
    private final com.openmason.main.plugins.EditorRegistries registries =
            new com.openmason.main.plugins.EditorRegistries();
    private final com.openmason.main.plugins.PluginManager pluginManager =
            new com.openmason.main.plugins.PluginManager(registries);
    private SkijaContext skijaContext;
    private SkijaTestPanel skijaTestPanel;
    /** Which workspace is in front. */
    private com.openmason.main.systems.layout.WorkspaceState workspaceState;
    private com.openmason.engine.ui.script.UiNativeHealth.Status uiNativeStatus;

    // State flags
    private boolean showHomeScreen = true;
    private boolean showModelEditor = false;
    private boolean shouldClose = false;
    private boolean cleanedUp = false;

    /**
     * Initialize and run the application.
     */
    public void run() {
        try {
            MainThreadExecutor.bindToCurrentThread();
            WindowsTaskbarIdentity.apply();
            omConfig = new omConfig();
            omLifecycle = new omLifecycle();

            // X11 (XWayland on Wayland desktops) so ImGui viewports can pop out into their own windows.
            com.openmason.engine.platform.window.DisplayBackend.initialize(
                    com.openmason.engine.platform.window.BackendPolicy.PREFER_X11);
            appWindow = new AppWindow(omConfig, this::requestApplicationExit);
            appWindow.create();
            imGuiBackend.initialize(window());
            initializeSkija();
            initializeUI();

            omLifecycle.setListeners(registries.lifecycle()::all);
            omLifecycle.onApplicationStarted();
            pluginManager.started();
            runMainLoop();

        } catch (Exception e) {
            logger.error("Failed to start OpenMason application", e);
            System.exit(1);
        } finally {
            cleanup();
        }
    }

    /** Native window handle, or {@code NULL} before creation / after destruction. */
    private long window() {
        return appWindow != null ? appWindow.handle() : NULL;
    }

    /**
     * Initialize the shared Skija DirectContext for high-quality 2D widget
     * rendering. Non-fatal on failure — Skija-backed widgets fall back to
     * ImGui draw-list rendering when no context is available.
     */
    private void initializeSkija() {
        // UI scripting and layout have no fallback (#292): hand-shake at launch, errors logged.
        uiNativeStatus = com.openmason.engine.ui.script.UiNativeHealth.check();
        try {
            skijaContext = SkijaContext.initialize();
            if (SkijaTestPanel.ENABLED) {
                skijaTestPanel = new SkijaTestPanel();
                logger.info("Skija test panel enabled (-Dopenmason.skija.test=true)");
            }
        } catch (Throwable t) {
            logger.error("Skija initialization failed — Skija widgets will fall back to ImGui", t);
            skijaContext = null;
        }
    }

    /**
     * Main render loop.
     */
    private void runMainLoop() {
        long window = window();
        AutoScreenshot shot = AutoScreenshot.fromProperty();
        while (!shouldClose && !glfwWindowShouldClose(window)) {
            glfwPollEvents();
            MainThreadExecutor.drain();
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

            imGuiBackend.beginFrame();

            renderUI();

            imGuiBackend.endFrame();

            imGuiBackend.handleMultiViewport();

            if (shot != null && shot.beforeSwap(window, imGuiBackend::captureSecondaryViewports)) {
                shouldClose = true;
            }
            glfwSwapBuffers(window);
        }
    }

    /**
     * Build the UI object graph and adopt its components. Components are adopted even
     * when composition fails part-way so {@link #cleanup()} can dispose what was created.
     */
    private void initializeUI() {
        UiComposition composition = new UiComposition(omConfig, window(),
                new UiComposition.Host() {
                    @Override
                    public void createNewProjectFile(String name, String directory, ProjectTemplate template,
                                                     String targetId) {
                        mainOpenMason.this.createNewProjectFile(name, directory, template, targetId);
                    }

                    @Override
                    public void openRecentProject(RecentProject project) {
                        mainOpenMason.this.openRecentProject(project);
                    }

                    @Override
                    public void transitionToHomeScreen() {
                        mainOpenMason.this.transitionToHomeScreen();
                    }

                    @Override
                    public void requestExit() {
                        shouldClose = true;
                    }
                }, registries);
        try {
            composition.compose();
        } finally {
            themeManager = composition.themeManager();
            projectHubScreen = composition.projectHubScreen();
            mainInterface = composition.mainInterface();
            viewportInterface = composition.viewportInterface();
            workspaceState = composition.workspaceState();
        }
        registerPlugins();
    }

    /**
     * Registers the editor's core features, then the built-in plugins, every plugin found on the
     * module path (#379) and the drop-in jars in {@code PluginManager.pluginDirs()}, then loads
     * the user's custom keybinds (after every plugin registered its commands, so none is dropped).
     */
    private void registerPlugins() {
        if (mainInterface == null) {
            logger.error("UI composition failed; plugins not registered");
            return;
        }
        registries.services().put(com.openmason.main.plugins.PluginManager.class, pluginManager);
        registries.services().put(com.openmason.main.plugins.EditorRegistries.class, registries);
        var keybinds = com.openmason.main.systems.keybinds.KeybindRegistry.getInstance();
        registries.forwardCommandsTo(keybinds);
        if (mainInterface.getViewport3D() != null) {
            mainInterface.getViewport3D().setContentProviders(registries.viewportContent()::all);
        }
        // The editor's own features first, through the same registrars; a failure here stops start-up.
        com.openmason.main.bootstrap.CoreFeatures.register(registries);
        // The module/class path first, then the drop-in jars (a duplicate id keeps the first).
        java.util.List<com.openmason.api.OpenMasonPlugin> discovered = new java.util.ArrayList<>(pluginManager.discover());
        discovered.addAll(pluginManager.discoverDropIns());
        pluginManager.registerAll(java.util.List.of(), discovered);
        new com.openmason.main.systems.menus.preferences.PreferencesManager().loadKeybindsIntoRegistry(keybinds);
    }

    /**
     * Render UI components based on visibility flags.
     */
    private void renderUI() {
        float deltaTime = ImGui.getIO().getDeltaTime();

        if (showHomeScreen) {
            renderComponent(projectHubScreen, deltaTime, "Project Hub");
        }

        if (showModelEditor) {
            renderComponent(mainInterface, deltaTime, "Main Interface");
        }
        // Each workspace's panels draw while it is the main window's front tab or a visible
        // popped-out window (the main interface has just submitted the dockspaces they dock into);
        // a dock may also tick while hidden.
        if (workspaceState != null) {
            for (var ws : workspaceState.workspaces()) {
                boolean shown = showModelEditor && mainInterface != null && mainInterface.isWorkspaceShown(ws.id());
                safeRender(() -> ws.dock().renderPanels(deltaTime, shown), ws.label());
            }
        }

        if (mainInterface != null && mainInterface.getUnifiedPreferencesWindow() != null) {
            safeRender(() -> mainInterface.getUnifiedPreferencesWindow().render(), "Preferences Window");
        }

        // Render unsaved changes dialog (must be rendered outside other windows for modal to work)
        if (mainInterface != null && mainInterface.getFileMenuHandler() != null) {
            safeRender(() -> mainInterface.getFileMenuHandler().getUnsavedChangesDialog().render(),
                    "Unsaved Changes Dialog");
        }

        // File > Import Model options / summary (#173)
        if (mainInterface != null && mainInterface.getFileMenuHandler() != null) {
            safeRender(() -> mainInterface.getFileMenuHandler().getModelImportDialog().render(),
                    "Model Import Dialog");
        }

        // Render delete-asset confirmation dialog (must be rendered outside other windows for modal to work)
        if (mainInterface != null && mainInterface.getDeleteAssetDialog() != null) {
            safeRender(() -> mainInterface.getDeleteAssetDialog().render(), "Delete Asset Dialog");
        }

        if (skijaTestPanel != null) {
            safeRender(() -> skijaTestPanel.render(), "Skija Test Panel");
        }
    }

    private void renderComponent(Object component, float deltaTime, String name) {
        if (component == null) return;

        safeRender(() -> {
            if (component instanceof ProjectHubScreen hub) {
                hub.render();
                hub.update(deltaTime);
            } else if (component instanceof MainImGuiInterface main) {
                main.render();
                main.update(deltaTime);
            }
        }, name);
    }

    private void safeRender(Runnable renderAction, String componentName) {
        try {
            renderAction.run();
        } catch (Exception e) {
            logger.error("Error rendering {}", componentName, e);
        }
    }

    /**
     * Request application exit. Shows the unsaved changes dialog if the model editor
     * is active and has unsaved changes, otherwise exits immediately.
     */
    private void requestApplicationExit() {
        if (showModelEditor && mainInterface != null) {
            mainInterface.requestExit();
        } else {
            shouldClose = true;
        }
    }

    /**
     * Transition to main interface from home screen.
     */
    private void transitionToMainInterface() {
        showHomeScreen = false;
        showModelEditor = true;

        // Reset all editor state for a clean session.
        // For blank template: this gives a fresh workspace.
        // For openRecentProject(): the subsequent openProjectFromHub() call
        // overwrites this reset with the saved project state.
        if (mainInterface != null) {
            mainInterface.resetEditorState();
        }
    }

    /**
     * Create a new project at {@code directory}/{@code name}.omp, pre-save it so
     * the file exists immediately, record it in recent projects, then open the
     * editor on the fresh project. A template's starter models are written beside
     * the .omp and its open-on-create model is loaded into the editor.
     */
    private java.nio.file.Path createNewProjectFile(String name, String directory, ProjectTemplate template,
                                                    String targetId) {
        String safeName = (name == null || name.isBlank()) ? "Untitled" : name.trim();
        if (directory == null || directory.isBlank()) {
            // No directory chosen — just open a fresh (unsaved) editor session.
            transitionToMainInterface();
            return null;
        }

        String fileName = safeName.replaceAll("[\\\\/:*?\"<>|]", "_") + ".omp";
        String path = java.nio.file.Path.of(directory, fileName).toString();

        // First use of the base folder (or a per-project subfolder) — make sure
        // the directory chain exists before the pre-save writes the .omp.
        AppPaths.ensureDir(java.nio.file.Path.of(directory));
        // Scenes live in their own subfolder.
        com.openmason.main.systems.project.ProjectLayout.ensureScaffold(java.nio.file.Path.of(directory));
        // Template models go down before the pre-save, whose browser refresh then lists them.
        com.openmason.api.target.GameTarget target =
                com.openmason.main.systems.target.GameTargets.shared().find(targetId).orElse(null);
        java.nio.file.Path openModel = TemplateScaffolder.scaffold(template, java.nio.file.Path.of(directory), target);

        transitionToMainInterface();
        boolean saved = mainInterface.saveNewProject(safeName, path, targetId);
        if (saved && projectHubScreen != null) {
            projectHubScreen.getRecentProjectsService().addProject(safeName, path);
        }
        if (openModel != null) {
            mainInterface.getModelOperations().loadOMOModel(openModel.toString());
        }
        logger.info("Created new project '{}' at {}", safeName, path);
        return saved ? java.nio.file.Path.of(path) : null;
    }

    /**
     * Open a recent project from the Project Hub.
     * Transitions to the main interface and loads the .OMP project file.
     */
    private void openRecentProject(RecentProject project) {
        transitionToMainInterface();

        if (project != null && project.getPath() != null && !project.getPath().isBlank()) {
            // Delegate to MainImGuiInterface to load the project via ProjectService
            mainInterface.openProjectFromHub(project.getPath());
            logger.info("Opening project from hub: {}", project.getPath());
        }
    }

    /**
     * Transition back to home screen from any tool.
     */
    private void transitionToHomeScreen() {
        showHomeScreen = true;
        showModelEditor = false;
        if (projectHubScreen != null) {
            projectHubScreen.onShown();
        }
    }

    /**
     * Cleanup all application resources (idempotent).
     */
    private void cleanup() {
        if (cleanedUp) return;
        cleanedUp = true;

        try {
            // Plugins and lifecycle listeners hear about shutdown while the UI and GL still exist.
            if (omLifecycle != null) {
                omLifecycle.notifyShuttingDown();
            }
            pluginManager.stopping();

            long window = window();
            if (window != NULL) {
                glfwMakeContextCurrent(window);
                cleanupOpenGLResources();
                imGuiBackend.shutdown();
            }

            if (omLifecycle != null) {
                omLifecycle.onApplicationShutdown();
            }

            cleanupGLFW();

        } catch (Exception e) {
            logger.error("Error during cleanup", e);
        }
    }

    private void cleanupOpenGLResources() {
        if (skijaTestPanel != null) {
            skijaTestPanel.close();
            skijaTestPanel = null;
        }
        // Hub owns Skija regions (FBOs/textures) — release them before the
        // SkijaContext that backs them is closed.
        if (projectHubScreen != null) {
            try {
                projectHubScreen.dispose();
            } catch (Exception e) {
                logger.error("Error disposing Project Hub", e);
            }
        }
        // Editor GPU resources: browser thumbnails + property panel Skija regions.
        if (mainInterface != null) {
            try {
                mainInterface.dispose();
            } catch (Exception e) {
                logger.error("Error disposing main interface resources", e);
            }
        }
        if (skijaContext != null) {
            skijaContext.close();
            skijaContext = null;
        }

        safeDispose(viewportInterface);
        safeDispose(themeManager);

        try {
            com.openmason.main.systems.menus.icons.MenuBarIconManager.getInstance().dispose();
        } catch (Exception e) {
            logger.error("Error cleaning up MenuBarIconManager", e);
        }

        try {
            com.openmason.main.systems.menus.dialogs.icons.PartShapeIconManager.getInstance().dispose();
        } catch (Exception e) {
            logger.error("Error cleaning up PartShapeIconManager", e);
        }
    }

    private void cleanupGLFW() {
        if (appWindow != null) {
            appWindow.destroy();
        }

        com.openmason.engine.platform.window.DisplayBackend.terminate();
    }

    private void safeDispose(Object resource) {
        if (resource == null) return;
        try {
            if (resource instanceof ViewportImGuiInterface v) v.dispose();
            else if (resource instanceof ThemeManager tm) tm.dispose();
        } catch (Exception e) {
            logger.error("Error disposing resource: {}", resource.getClass().getSimpleName(), e);
        }
    }

    /**
     * Application entry point.
     */
    public static void main(String[] args) {
        try {
            new mainOpenMason().run();
        } catch (Exception e) {
            logger.error("Failed to launch OpenMason application", e);
            System.exit(1);
        }
    }
}
