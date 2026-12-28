package com.openmason.main.systems.mcp;

import com.openmason.api.mcp.McpToolContribution;
import com.openmason.main.systems.particles.mcp.FxCaptureService;
import com.openmason.main.systems.particles.mcp.FxDocumentService;
import com.openmason.main.systems.particles.mcp.FxToolDefinitions;
import com.openmason.main.systems.scripting.mcp.ScriptLibraryService;
import com.openmason.main.systems.scripting.mcp.ScriptLibraryToolDefinitions;
import com.openmason.main.systems.scripting.mcp.ScriptingService;
import com.openmason.main.systems.scripting.mcp.ScriptingToolDefinitions;

import java.util.List;

/**
 * The built-in MCP tool groups, each contributed by the built-in plugin that owns its feature.
 * Ids name the per-group tool-surface snapshots ({@code src/test/resources/mcp/tools/<id>.txt}).
 */
public final class BuiltinMcpTools {

    private BuiltinMcpTools() {
    }

    // ── openmason.core ──────────────────────────────────────────────────────

    public static final McpToolContribution SAVE = new McpToolContribution("core.save",
            "Where files may be saved, and the state of a pending Save Sheet prompt",
            c -> new SaveToolDefinitions(McpSharedServices.of(c).writes(), c.mapper()).registerAll(c.registry()));

    public static final McpToolContribution MODEL_FILES = new McpToolContribution("core.model-files",
            "Model files: new, open, save, import glTF/OBJ, sprite to mesh",
            c -> {
                McpSharedServices s = McpSharedServices.of(c);
                new ModelFileToolDefinitions(s.modelFiles(),
                        new SpriteMeshService(s.modelFiles(), s.texture(), s.writes()), c.mapper())
                        .registerAll(c.registry());
            });

    /** The Project Hub's create/open flows (project_info / _list / _create / _open). */
    public static final McpToolContribution PROJECTS = new McpToolContribution("core.projects",
            "Projects: current project, list, create, open",
            c -> new ProjectToolDefinitions(new ProjectSessionService(McpSharedServices.of(c).editor()), c.mapper())
                    .registerAll(c.registry()));

    public static final McpToolContribution MODEL = new McpToolContribution("core.model",
            "Model parts and geometry: create/transform parts, edit vertices/edges/faces, shading", c -> {
        new OpenMasonToolDefinitions(McpSharedServices.of(c).model(), c.mapper()).registerAll(c.registry());
        // Smooth shading (#169): shading_set / shading_sharp / shading_get.
        new ShadingToolDefinitions(new ShadingEditingService(McpSharedServices.of(c).editor()), c.mapper())
                .registerAll(c.registry());
    });

    public static final McpToolContribution BONES = new McpToolContribution("core.bones",
            "Skeleton bones: create, parent, transform, bind parts",
            c -> new BoneToolDefinitions(McpSharedServices.of(c).bones(), c.mapper()).registerAll(c.registry()));

    /**
     * Skin weights (rig revamp): info, get/set, auto weights, clean-up, mirror, brush dabs; plus the other
     * per-vertex deformation data, shape keys ({@code morph_*}, #171) and vertex groups ({@code vgroup_*}, #172).
     */
    public static final McpToolContribution SKIN = new McpToolContribution("core.skin",
            "Skin weights, shape keys (morph_*) and vertex groups (vgroup_*)", c -> {
        new SkinToolDefinitions(McpSharedServices.of(c).skin(), c.mapper()).registerAll(c.registry());
        new VertexDataToolDefinitions(new VertexDataEditingService(McpSharedServices.of(c).editor()), c.mapper())
                .registerAll(c.registry());
    });

    public static final McpToolContribution ATTACHMENTS = new McpToolContribution("core.attachments",
            "Sockets (attachment points) on the model",
            c -> new AttachmentToolDefinitions(McpSharedServices.of(c).attachments(), c.mapper()).registerAll(c.registry()));

    public static final McpToolContribution VIEWPORT = new McpToolContribution("core.viewport",
            "Viewport camera, gizmo, previews and screenshots (viewport_capture)", c -> {
        // The previews (the Animation tab, the open animation graph) for viewport_capture {view} and viewport_eyes.
        java.util.function.Function<String, PreviewViewport> previews = name -> {
            Class<? extends PreviewViewport> cls = switch (name) {
                case "animation" -> com.openmason.main.systems.animation.AnimationWorkspace.class;
                case "animgraph" -> com.openmason.main.systems.animgraph.AnimGraphCapture.class;
                default -> null;
            };
            if (cls == null) return null;
            var editor = McpSharedServices.of(c).editor();
            return (editor != null ? editor.registry().find(cls).map(PreviewViewport.class::cast)
                    : java.util.Optional.<PreviewViewport>empty())
                    .or(() -> c.services().find(cls).map(PreviewViewport.class::cast)).orElse(null);
        };
        new ViewportToolDefinitions(new ViewportCaptureService(McpSharedServices.of(c).editor(), previews),
                new ViewportViewService(McpSharedServices.of(c).editor()), c.mapper(), previews)
                .registerAll(c.registry());
    });

    public static final McpToolContribution SCENE = new McpToolContribution("core.scene",
            "Scenes: place and transform model instances",
            c -> new SceneToolDefinitions(new SceneEditingService(McpSharedServices.of(c).editor()),
                    McpSharedServices.of(c).writes(), c.mapper()).registerAll(c.registry()));

    public static final McpToolContribution INSPECTION = new McpToolContribution("core.inspection",
            "Model checks: describe as text, face winding",
            c -> new ModelInspectionToolDefinitions(new ModelInspectionService(McpSharedServices.of(c).editor(),
                    McpSharedServices.of(c).faceTexture(), c.mapper()), c.mapper()).registerAll(c.registry()));

    public static final McpToolContribution KNOWLEDGE = new McpToolContribution("core.knowledge",
            "Built-in art knowledge packs: modelling, texturing, animation, formats",
            c -> new KnowledgeToolDefinitions(c.mapper(), c.capabilities().libalexRecall(),
                    c.services().require(KnowledgeBase.class)).registerAll(c.registry()));

    public static final McpToolContribution META = new McpToolContribution("core.meta",
            "Orientation: model summary, the API guide, undo/redo", c -> {
        McpSharedServices s = McpSharedServices.of(c);
        new MetaToolDefinitions(new ModelSummaryService(s.editor()), s.model(), s.texture(), s.bones(),
                s.skin(), s.attachments(), s.animation(), new VertexDataEditingService(s.editor()), c.mapper(),
                c.services().require(McpGuide.class))
                .registerAll(c.registry());
    });

    // ── openmason.texture ───────────────────────────────────────────────────

    public static final McpToolContribution TEXTURE = new McpToolContribution("texture.editor",
            "Texture editor: canvas pixels, shapes, layers, palettes, projects", c -> {
        McpSharedServices s = McpSharedServices.of(c);
        new TextureToolDefinitions(s.texture(), new CanvasCaptureService(s.editor()), s.writes(), c.mapper())
                .registerAll(c.registry());
        new PaletteToolDefinitions(new PaletteEditingService(s.editor()), c.mapper()).registerAll(c.registry());
    });

    public static final McpToolContribution FACE_TEXTURES = new McpToolContribution("texture.faces",
            "Per-face model textures: create, read, paint",
            c -> new FaceTextureToolDefinitions(McpSharedServices.of(c).faceTexture(), c.mapper()).registerAll(c.registry()));

    // ── openmason.animation ─────────────────────────────────────────────────

    /** Animation authoring (OM #165): .omanim clips through the clip open in the Animation tab. */
    public static final McpToolContribution ANIMATION = new McpToolContribution("animation",
            "Animation clips (.omanim): keys, layers, pose, playback, retarget", c ->
            new com.openmason.main.systems.animation.mcp.AnimationToolDefinitions(
                    new com.openmason.main.systems.animation.mcp.AnimationEditingService(
                            () -> {
                                var editor = McpSharedServices.of(c).editor();
                                var cls = com.openmason.main.systems.animation.AnimationSessions.class;
                                return (editor != null ? editor.registry().find(cls) : java.util.Optional.<
                                        com.openmason.main.systems.animation.AnimationSessions>empty())
                                        .or(() -> c.services().find(cls)).orElse(null);
                            },
                            McpSharedServices.of(c).writes()),
                    c.mapper()).registerAll(c.registry()));

    // ── openmason.ui ────────────────────────────────────────────────────────

    /** UI Editor (#324): documents, inspection, op batches (one undo step each), preview, files. */
    public static final McpToolContribution UI = new McpToolContribution("ui",
            "UI documents (.omui): tree, op batches, preview, export", c -> {
        McpSharedServices s = McpSharedServices.of(c);
        new UiToolDefinitions(UiEditingService.forInterface(s.editor(), s.writes(), c.mapper()), c.mapper())
                .registerAll(c.registry());
    });

    // ── openmason.scripting ─────────────────────────────────────────────────

    public static final McpToolContribution SCRIPTING = new McpToolContribution("scripting.run",
            "Run Python scripts or JSON op batches (multi-step edits, one undo step)",
            c -> new ScriptingToolDefinitions(new ScriptingService(McpSharedServices.of(c).editor(), c.mapper()),
                    c.mapper()).registerAll(c.registry()));

    public static final McpToolContribution SCRIPT_LIBRARY = new McpToolContribution("scripting.library",
            "Saved scripts of the project: list, read, save",
            c -> new ScriptLibraryToolDefinitions(new ScriptLibraryService(McpSharedServices.of(c).editor()),
                    c.mapper()).registerAll(c.registry()));

    // ── openmason.particles ─────────────────────────────────────────────────

    /** FX systems (OM #101): .omfx v2 documents, edits, sprites, headless simulation, capture, files. */
    public static final McpToolContribution PARTICLES = new McpToolContribution("particles",
            "Particle FX (.omfx): edit, simulate, capture, export", c ->
            new FxToolDefinitions(new FxDocumentService(McpSharedServices.of(c).writes()), new FxCaptureService(),
                    c.mapper()).registerAll(c.registry()));

    // ── openmason.character ─────────────────────────────────────────────────

    /** Characters (OM #163): .omchar characterization, one open character with its undo history. */
    public static final McpToolContribution CHARACTER = new McpToolContribution("character",
            "Characters (.omchar): bone mapping, sockets, validation", c ->
            new com.openmason.main.systems.character.mcp.CharacterToolDefinitions(
                    new com.openmason.main.systems.character.mcp.CharacterEditingService(
                            // The editor's registry holds the tab's session (the build context's own registry
                            // only carries MCP services); tests may publish one in the build context instead.
                            () -> {
                                var editor = McpSharedServices.of(c).editor();
                                var cls = com.openmason.main.systems.character.CharacterSessions.class;
                                return (editor != null ? editor.registry().find(cls) : java.util.Optional.<
                                        com.openmason.main.systems.character.CharacterSessions>empty())
                                        .or(() -> c.services().find(cls)).orElse(null);
                            },
                            McpSharedServices.of(c).writes()),
                    c.mapper()).registerAll(c.registry()));

    /** Animation graphs (OM #164): .omanimgraph editing, preview and debugging, one open graph with its undo history. */
    public static final McpToolContribution ANIMGRAPH = new McpToolContribution("animgraph",
            "Animation graphs (.omanimgraph): edit, evaluate, preview", c ->
            new com.openmason.main.systems.animgraph.mcp.AnimGraphToolDefinitions(
                    new com.openmason.main.systems.animgraph.mcp.AnimGraphEditingService(
                            () -> {
                                var editor = McpSharedServices.of(c).editor();
                                var cls = com.openmason.main.systems.animgraph.AnimGraphSessions.class;
                                return (editor != null ? editor.registry().find(cls) : java.util.Optional.<
                                        com.openmason.main.systems.animgraph.AnimGraphSessions>empty())
                                        .or(() -> c.services().find(cls)).orElse(null);
                            },
                            McpSharedServices.of(c).writes()),
                    c.mapper()).registerAll(c.registry()));

    /** Every built-in group, in the order the built-in plugins register them. */
    public static List<McpToolContribution> all() {
        return List.of(SAVE, PROJECTS, MODEL_FILES, MODEL, BONES, SKIN, ATTACHMENTS, VIEWPORT, SCENE, INSPECTION, KNOWLEDGE, META,
                TEXTURE, FACE_TEXTURES, ANIMATION, UI, SCRIPTING, SCRIPT_LIBRARY, PARTICLES, CHARACTER, ANIMGRAPH);
    }
}
