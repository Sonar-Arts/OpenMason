package com.openmason.main.bootstrap;

import com.openmason.api.PluginContext;
import com.openmason.api.PluginInfo;
import com.openmason.api.ServiceRegistry;
import com.openmason.api.files.FileOpener;
import com.openmason.api.menu.MenuItem;
import com.openmason.api.menu.MenuSection;
import com.openmason.api.menu.TopMenu;
import com.openmason.api.lifecycle.LifecycleListener;
import com.openmason.api.workspace.WorkspaceDescriptor;
import com.openmason.api.workspace.WorkspaceDock;
import com.openmason.main.plugins.EditorRegistries;
import com.openmason.main.plugins.PluginManager;
import com.openmason.main.plugins.PluginsPreferencePage;
import com.openmason.main.systems.MainDockLayout;
import com.openmason.main.systems.io.BuiltinFileTypes;
import com.openmason.main.systems.layout.BuiltinWorkspaces;
import com.openmason.main.systems.layout.MainLayoutBuilder;
import com.openmason.main.systems.layout.SceneWorkspaceDock;
import com.openmason.main.systems.layout.WorkspaceState;
import com.openmason.main.systems.menus.EditMenuHandler;
import com.openmason.main.systems.menus.FileMenuHandler;
import com.openmason.main.systems.menus.ViewMenuHandler;
import com.openmason.main.systems.menus.mainHub.services.TemplateService;
import com.openmason.main.systems.menus.preferences.PreferencesPageRenderer;
import com.openmason.main.systems.menus.preferences.PreferencesWindow;
import com.openmason.main.systems.services.ModelOperationService;
import com.openmason.main.systems.services.ProjectDirectory;
import com.openmason.main.systems.stateHandling.UIVisibilityState;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.nio.file.Path;
import java.util.List;
import java.util.Set;

/**
 * The editor's own features, registered through the same {@link PluginContext} registrars as
 * plugins (#379) so the registries are the one source of truth for what the editor has, but not
 * plugins themselves: they always ship, are not listed on the Plugins page, register before any
 * plugin, and a failure here stops start-up instead of being rolled back quietly.
 *
 * <p>The Scene workspace and the general features, then the file types of what the C++ editor edits. Everything is owned by {@link #ID}, which a
 * plugin may name in {@code requires()} (it is always satisfied).
 */
public final class CoreFeatures {

    private static final Logger logger = LoggerFactory.getLogger(CoreFeatures.class);

    /** Owner id of the core contributions; always active for {@code requires()} checks. */
    public static final String ID = PluginManager.CORE_ID;

    /** How the core appears as a contribution owner. */
    public static final PluginInfo INFO = new PluginInfo(ID, "Open Mason", "1.0", Set.of(), true,
            CoreFeatures.class.getModule().isNamed() ? CoreFeatures.class.getModule().getName() : "unnamed");

    private CoreFeatures() {
    }

    /**
     * Registers every core feature. Throws when one cannot register: the editor must not start
     * with a core feature silently missing.
     */
    public static void register(EditorRegistries registries) {
        PluginContext context = registries.contextFor(INFO);
        general(context);
        uiEditor(context);
        textures(context);
        animation(context);
        particles(context);
        character(context);
        animGraph(context);
        logger.info("[core] registered: {}", contributionSummary(registries));
    }

    private static String contributionSummary(EditorRegistries registries) {
        return registries.all().stream()
                .filter(c -> !c.ownedBy(ID).isEmpty())
                .map(c -> c.ownedBy(ID).size() + " " + c.kind())
                .toList().toString();
    }

    /**
     * The Scene workspace (the model editor), the File/Edit/View/Tools/About menus, the
     * model/scene/project/PNG file types, the general preference pages (plus the Plugins page) and the blank template.
     */
    private static void general(PluginContext context) {
        ServiceRegistry services = context.services();

        context.workspaces().register(WorkspaceDescriptor.builder(BuiltinWorkspaces.MODELING, "Scene")
                .description("Models, textures and scenes")
                .layoutVersion(MainLayoutBuilder.LAYOUT_VERSION)
                .dockspaceName(MainDockLayout.DOCKSPACE_ID)
                .dock(services.require(SceneWorkspaceDock.class))
                .build());

        UIVisibilityState ui = services.require(UIVisibilityState.class);
        context.menus().register(TopMenu.of(TopMenu.FILE, "File", 100));
        context.menus().register(TopMenu.of(TopMenu.EDIT, "Edit", 200));
        context.menus().register(TopMenu.of(TopMenu.VIEW, "View", 300));
        context.menus().register(TopMenu.of(TopMenu.TOOLS, "Tools", 400));
        context.menus().register(new TopMenu(TopMenu.ABOUT, "About", 900, ui::showAbout));
        context.menuEntries().register(new MenuSection("core.file", TopMenu.FILE, 100,
                services.require(FileMenuHandler.class)::renderItems));
        context.menuEntries().register(new MenuSection("core.edit", TopMenu.EDIT, 100,
                services.require(EditMenuHandler.class)::renderItems));
        context.menuEntries().register(new MenuSection("core.view", TopMenu.VIEW, 100,
                services.require(ViewMenuHandler.class)::renderItems));

        context.fileTypes().register(BuiltinFileTypes.OMO);
        context.fileTypes().register(BuiltinFileTypes.OMSC);
        context.fileTypes().register(BuiltinFileTypes.OMP);
        context.fileTypes().register(BuiltinFileTypes.PNG);
        context.fileOpeners().register(new FileOpener(BuiltinFileTypes.OMO.id(),
                path -> services.require(ModelOperationService.class).loadOMOModel(path.toString())));
        // glTF / OBJ (#173): opening one shows File > Import Model's options for it.
        context.fileTypes().register(BuiltinFileTypes.GLTF);
        context.fileTypes().register(BuiltinFileTypes.OBJ);
        for (var type : List.of(BuiltinFileTypes.GLTF, BuiltinFileTypes.OBJ)) {
            context.fileOpeners().register(new FileOpener(type.id(),
                    path -> services.require(FileMenuHandler.class).getModelImportDialog().show(path)));
        }
        // The importer as an entity-model format: imported models work wherever an attachable model does.
        com.openmason.engine.format.spi.Formats.register(
                new com.openmason.main.systems.io.ImportedModelCodec());

        PreferencesPageRenderer pages = services.require(PreferencesWindow.class).getPageRenderer();
        context.preferencePages().register(pages.modelEditorPage());
        context.preferencePages().register(pages.foldersPage());
        context.preferencePages().register(pages.keybindsPage());
        context.preferencePages().register(pages.commonPage());
        context.preferencePages().register(new PluginsPreferencePage(services.require(PluginManager.class),
                services.require(EditorRegistries.class)));

        context.templates().register(TemplateService.blankTemplate());
    }

    /** UI documents. Their workspace is the C++ editor's (OM #210), as all of what follows. */
    private static void uiEditor(PluginContext context) {
        context.fileTypes().register(BuiltinFileTypes.OMUI);
        context.fileTypes().register(BuiltinFileTypes.SBUI);
    }

    /** Textures (OM #208). */
    private static void textures(PluginContext context) {
        context.fileTypes().register(BuiltinFileTypes.OMT);
    }

    /** Animation clips (OM #204). */
    private static void animation(PluginContext context) {
        context.fileTypes().register(BuiltinFileTypes.OMANIM);
    }

    /** Particle FX (OM #209). */
    private static void particles(PluginContext context) {
        context.fileTypes().register(BuiltinFileTypes.OMFX);
        // The neutral source format is itself an export target (#102): the plugin point is exercised by the core.
        // Game plugins add their shipped containers the same way.
        context.fxExporters().register(new com.openmason.api.fx.FxExportTarget("openmason.omfx",
                "Open Mason FX (.omfx v2)", BuiltinFileTypes.OMFX, null,
                in -> com.openmason.engine.rendering.particles.omfx.OmfxCodec.write(in.document())));
    }

    /** Characters (OM #202). */
    private static void character(PluginContext context) {
        context.fileTypes().register(BuiltinFileTypes.OMCHAR);
    }

    /** Animation graphs (OM #203). */
    private static void animGraph(PluginContext context) {
        context.fileTypes().register(BuiltinFileTypes.OMANIMGRAPH);
    }
}
