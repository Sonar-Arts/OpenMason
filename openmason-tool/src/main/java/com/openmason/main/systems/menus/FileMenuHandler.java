package com.openmason.main.systems.menus;

import com.openmason.main.systems.menus.dialogs.FileDialogService;
import com.openmason.main.systems.menus.dialogs.HomeScreenDialog;
import com.openmason.main.systems.menus.dialogs.ModelImportDialog;
import com.openmason.main.systems.menus.dialogs.UnsavedChangesDialog;
import com.openmason.main.systems.menus.mainHub.services.RecentProjectsService;
import com.openmason.main.systems.project.ProjectService;
import com.openmason.main.systems.services.ModelOperationService;
import com.openmason.main.systems.services.StatusService;
import com.openmason.main.systems.stateHandling.ModelState;
import com.openmason.main.systems.keybinds.KeybindRegistry;
import com.openmason.main.systems.stateHandling.UIVisibilityState;
import com.openmason.main.systems.viewport.ViewportKeybindActions;
import com.openmason.main.systems.ViewportController;
import com.openmason.main.systems.LogoManager;
import com.openmason.main.systems.themes.core.ThemeManager;
import imgui.ImGui;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

/**
 * File menu handler.
 * Follows Single Responsibility Principle - only handles file menu operations.
 */
public class FileMenuHandler {

    private static final Logger logger = LoggerFactory.getLogger(FileMenuHandler.class);

    private final ModelState modelState;
    private final ModelOperationService modelOperations;
    private final FileDialogService fileDialogService;
    private final StatusService statusService;
    private final HomeScreenDialog homeScreenDialog;
    private final UnsavedChangesDialog unsavedChangesDialog;
    private final ModelImportDialog modelImportDialog;

    private ViewportController viewport;
    private LogoManager logoManager;
    private ThemeManager themeManager;
    private Runnable backToHomeCallback;
    private Runnable exitCallback;

    private ProjectService projectService;
    private Runnable onProjectPathChanged;
    private UIVisibilityState uiVisibilityState;
    private RecentProjectsService recentProjectsService;

    public FileMenuHandler(ModelState modelState, ModelOperationService modelOperations,
                           FileDialogService fileDialogService, StatusService statusService) {
        this.modelState = modelState;
        this.modelOperations = modelOperations;
        this.fileDialogService = fileDialogService;
        this.statusService = statusService;
        this.homeScreenDialog = new HomeScreenDialog();
        this.unsavedChangesDialog = new UnsavedChangesDialog();
        this.modelImportDialog = new ModelImportDialog(modelOperations, modelState, statusService);
    }

    /** File > Import Model's options + summary dialog (#173); rendered every frame by the shell. */
    public ModelImportDialog getModelImportDialog() {
        return modelImportDialog;
    }

    /** Asks for a glTF / OBJ file, then shows the import options for it. */
    public void showImportModelDialog() {
        fileDialogService.showOpenDialog(FileDialogService.StartIn.LAST_USED,
                path -> modelImportDialog.show(java.nio.file.Path.of(path)),
                com.openmason.main.systems.io.BuiltinFileTypes.GLTF, com.openmason.main.systems.io.BuiltinFileTypes.OBJ);
    }

    /**
     * Set viewport reference for cleanup on exit.
     */
    public void setViewport(ViewportController viewport) {
        this.viewport = viewport;
    }

    /**
     * Set logo manager reference for cleanup on exit.
     */
    public void setLogoManager(LogoManager logoManager) {
        this.logoManager = logoManager;
    }

    /**
     * Set theme manager reference for cleanup on exit.
     */
    public void setThemeManager(ThemeManager themeManager) {
        this.themeManager = themeManager;
    }

    /**
     * Set callback for returning to Home screen.
     * Wires the HomeScreenDialog with save and navigate actions.
     */
    public void setBackToHomeCallback(Runnable callback) {
        this.backToHomeCallback = callback;
        homeScreenDialog.setCallbacks(
                this::saveProject,
                callback
        );
    }

    /**
     * Set callback for exiting the application.
     * Wires the UnsavedChangesDialog with save-then-exit, discard-and-exit, and cancel actions.
     *
     * @param exitCallback called to perform the actual application exit
     */
    public void setExitCallback(Runnable exitCallback) {
        this.exitCallback = exitCallback;
        unsavedChangesDialog.setCallbacks(
                () -> { saveProject(); exitCallback.run(); },
                () -> {
                    exitCallback.run();
                },
                () -> logger.debug("Exit cancelled by user")
        );
    }

    /**
     * Set project service for project-level save/load operations.
     */
    /**
     * Fired just before a different project is opened, so the scene layer can drop the
     * outgoing project's scene. Separate from {@link #onProjectPathChanged}: that one
     * also fires on Save As, where the session continues and the scene must survive.
     */
    private Runnable onProjectSessionBoundary;

    public void setOnProjectSessionBoundary(Runnable callback) {
        this.onProjectSessionBoundary = callback;
    }

    /**
     * The open project's game target (#380): None makes it a project-only project; a target whose
     * plugin is not installed shows as such and stays selected until the user picks another.
     */
    private void renderGameTargetMenu(boolean hasProject) {
        if (!ImGui.beginMenu("Game Target", hasProject)) {
            return;
        }
        String current = projectService.getTargetId();
        if (ImGui.menuItem("None (project only)", "", current == null)) {
            changeTarget(null);
        }
        java.util.List<com.openmason.api.target.GameTarget> targets =
                com.openmason.main.systems.target.GameTargets.shared().all();
        for (com.openmason.api.target.GameTarget t : targets) {
            if (ImGui.menuItem(t.displayName() + "##target_" + t.id(), "", t.id().equals(current))) {
                changeTarget(t.id());
            }
        }
        if (current != null && targets.stream().noneMatch(t -> t.id().equals(current))) {
            ImGui.menuItem(current + " (not installed)", "", true, false);
        }
        ImGui.endMenu();
    }

    private void changeTarget(String id) {
        projectService.setTargetId(id);
        if (statusService != null) {
            statusService.updateStatus(id == null ? "Project has no game target (project only)"
                    : "Project game target: " + id + " (save the project to keep it)");
        }
    }

    public void setProjectService(ProjectService projectService) {
        this.projectService = projectService;
        modelImportDialog.setProjectDirectory(() -> {
            String omp = projectService != null ? projectService.getCurrentProjectPath() : null;
            if (omp == null || omp.isBlank()) return null;
            java.nio.file.Path parent = java.nio.file.Path.of(omp).getParent();
            return parent != null ? parent.toString() : null;
        });
    }

    /**
     * Set UI visibility state for project state extraction.
     */
    public void setUIVisibilityState(UIVisibilityState uiVisibilityState) {
        this.uiVisibilityState = uiVisibilityState;
    }

    /**
     * Set recent projects service for tracking saved/opened projects.
     */
    public void setRecentProjectsService(RecentProjectsService recentProjectsService) {
        this.recentProjectsService = recentProjectsService;
    }

    /**
     * Set the callback fired whenever the current project path changes
     * (open, save-as), so dependents like the Project Browser can re-root.
     */
    public void setOnProjectPathChanged(Runnable callback) {
        this.onProjectPathChanged = callback;
    }

    private void notifyProjectPathChanged() {
        if (onProjectPathChanged != null) {
            onProjectPathChanged.run();
        }
    }

    /**
     * Get the unsaved changes dialog for rendering in the main UI.
     * @return the unsaved changes dialog instance
     */
    public UnsavedChangesDialog getUnsavedChangesDialog() {
        return unsavedChangesDialog;
    }

    /**
     * Render the file menu's items (inside the open menu; the menu bar draws the menu itself) with grouped sections.
     */
    public void renderItems() {
        // --- New / Open ---
        if (ImGui.menuItem("New Model")) {
            modelOperations.newModel();
        }

        if (ImGui.menuItem("Open Model...", shortcut(ViewportKeybindActions.OPEN_MODEL))) {
            modelOperations.openOMOModel();
        }

        if (ImGui.menuItem("Import Model...")) {
            showImportModelDialog();
        }

        if (ImGui.menuItem("Open Project...")) {
            openProject();
        }

        ImGui.separator();

        // --- Save (Model) ---
        boolean canSave = modelState.canSaveModel() && modelState.hasUnsavedChanges();
        if (ImGui.menuItem("Save Model", shortcut(ViewportKeybindActions.SAVE_MODEL), false, canSave)) {
            modelOperations.saveModel();
        }

        boolean canSaveAs = modelState.canSaveModel();
        if (ImGui.menuItem("Save Model As...", "", false, canSaveAs)) {
            modelOperations.saveModelAs();
        }

        ImGui.separator();

        // --- Save (Project) ---
        boolean hasProject = projectService != null && projectService.hasCurrentProject();
        if (ImGui.menuItem("Save Project", "", false, hasProject)) {
            saveProject();
        }

        if (ImGui.menuItem("Save Project As...")) {
            saveProjectAs();
        }

        renderGameTargetMenu(hasProject);

        ImGui.separator();

        // --- Exit ---
        if (ImGui.menuItem("Exit", "Alt+F4")) {
            exitApplication();
        }
    }

    /**
     * Request navigation to the Home Screen.
     * Shows the HomeScreenDialog if there are unsaved changes, otherwise navigates directly.
     */
    public void requestHomeScreen() {
        boolean projectUnsaved = projectService != null && projectService.hasUnsavedChanges();
        boolean modelUnsaved = modelState.isModelLoaded() && modelState.hasUnsavedChanges();
        homeScreenDialog.show(projectUnsaved || modelUnsaved);
    }

    /**
     * Get the home screen dialog for rendering in the main UI.
     */
    public HomeScreenDialog getHomeScreenDialog() {
        return homeScreenDialog;
    }

    /**
     * Open project from .OMP file.
     */
    private void openProject() {
        if (projectService == null || viewport == null) {
            statusService.updateStatus("Project service not initialized");
            return;
        }

        // Opening replaces the session, so unsaved work gets the same prompt as exit.
        if (hasAnyUnsavedChanges()) {
            unsavedChangesDialog.showOnce(
                    () -> { saveProject(); showOpenProjectDialog(); },
                    this::showOpenProjectDialog,
                    () -> logger.debug("Open project cancelled by user"));
            return;
        }
        showOpenProjectDialog();
    }

    private void showOpenProjectDialog() {
        fileDialogService.showOpenOMPDialog(filePath -> {
            // Drop the outgoing project's scene BEFORE opening: its models resolve
            // against the old root, and openProject restores the new project's own scene.
            if (onProjectSessionBoundary != null) {
                onProjectSessionBoundary.run();
            }
            boolean success = projectService.openProject(filePath, viewport, modelState,
                    uiVisibilityState, modelOperations);
            if (success) {
                statusService.updateStatus("Project opened: " + projectService.getCurrentProjectName());
                addToRecentProjects(projectService.getCurrentProjectName(), filePath);
                notifyProjectPathChanged();
            } else {
                statusService.updateStatus("Failed to open project");
            }
        });
    }

    /** Project or active model dirty. */
    private boolean hasAnyUnsavedChanges() {
        boolean projectUnsaved = projectService != null
                && projectService.hasCurrentProject()
                && projectService.hasUnsavedChanges();
        boolean modelUnsaved = modelState.isModelLoaded() && modelState.hasUnsavedChanges();
        return projectUnsaved || modelUnsaved;
    }

    /**
     * Save project to current path.
     * Also saves the active .OMO model file if one is loaded.
     */
    private void saveProject() {
        if (projectService == null || viewport == null) {
            statusService.updateStatus("Project service not initialized");
            return;
        }

        // Save the active .OMO model alongside the project
        saveActiveModel();

        boolean success = projectService.saveProject(viewport, modelState, uiVisibilityState);
        if (success) {
            statusService.updateStatus("Project saved: " + projectService.getCurrentProjectName());
            addToRecentProjects(projectService.getCurrentProjectName(), projectService.getCurrentProjectPath());
        } else {
            statusService.updateStatus("Failed to save project");
        }
    }

    /**
     * Save project to a new path (Save As).
     * Also saves the active .OMO model file if one is loaded.
     */
    private void saveProjectAs() {
        if (projectService == null || viewport == null) {
            statusService.updateStatus("Project service not initialized");
            return;
        }

        fileDialogService.showSaveOMPDialog(filePath -> {
            // Save the active .OMO model alongside the project
            saveActiveModel();

            boolean success = projectService.saveProjectAs(filePath, viewport, modelState,
                    uiVisibilityState, null);
            if (success) {
                statusService.updateStatus("Project saved as: " + projectService.getCurrentProjectName());
                addToRecentProjects(projectService.getCurrentProjectName(), projectService.getCurrentProjectPath());
                notifyProjectPathChanged();
            } else {
                statusService.updateStatus("Failed to save project");
            }
        });
    }

    /**
     * Save the active .OMO model if one is loaded and has a file path.
     * Called automatically when saving a project so model changes are not lost. The untouched default blank model
     * is not saved: it is not a document yet, so a project that never modelled anything gets no {@code .omo}.
     */
    private void saveActiveModel() {
        if (modelOperations != null && modelOperations.isPristineDefault()) {
            logger.debug("Untouched default model: not saved with the project");
            return;
        }
        if (modelOperations != null && modelState.canSaveModel()) {
            modelOperations.saveModel();
            logger.debug("Active model saved alongside project");
        }
    }

    /**
     * Add a project to the recent projects list.
     */
    private void addToRecentProjects(String name, String path) {
        if (recentProjectsService != null && path != null && !path.isBlank()) {
            recentProjectsService.addProject(name, path);
            logger.debug("Added to recent projects: {}", path);
        }
    }

    /**
     * Request application exit.
     * Shows the unsaved changes dialog if there are unsaved changes (project or model level),
     * otherwise exits directly.
     */
    public void requestExit() {
        if (hasAnyUnsavedChanges()) {
            unsavedChangesDialog.show();
        } else {
            performExit();
        }
    }

    /**
     * Exit application with cleanup.
     */
    private void exitApplication() {
        requestExit();
    }

    /**
     * Perform the actual application exit with resource cleanup.
     */
    private void performExit() {
        if (exitCallback != null) {
            exitCallback.run();
        } else {
            if (viewport != null) {
                viewport.cleanup();
            }
            if (logoManager != null) {
                logoManager.dispose();
            }
            if (themeManager != null) {
                themeManager.dispose();
            }
            System.exit(0);
        }
    }

    /** Shortcut column from the keybind registry, so a rebind never leaves it stale. */
    private static String shortcut(String actionId) {
        return KeybindRegistry.getInstance().getShortcutDisplayName(actionId);
    }
}
