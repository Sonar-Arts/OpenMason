package com.openmason.main.systems.mcp;

import com.fasterxml.jackson.databind.JsonNode;
import com.fasterxml.jackson.databind.ObjectMapper;

import java.util.List;

import static com.openmason.main.systems.mcp.McpArgs.optFloatBoxed;
import static com.openmason.main.systems.mcp.McpArgs.optInt;
import static com.openmason.main.systems.mcp.McpArgs.optString;
import static com.openmason.main.systems.mcp.McpArgs.optStringList;
import static com.openmason.main.systems.mcp.McpArgs.optVec3;

/**
 * Registers MCP tools for the 3D viewport itself (as opposed to the model
 * loaded in it): {@link ViewportCaptureService} plus the view-only camera and
 * gizmo controls of {@link ViewportViewService} (no undo entries, no dirty flag).
 */
public final class ViewportToolDefinitions {

    /** Shared by the camera tools: the state they all return and the axis conventions. */
    private static final String CAMERA_STATE = " Returns {mode, target, distance, yaw, pitch, fov, eye, forward, "
            + "aspect, model_transform_identity}. Orbit camera, Y up, degrees: eye = target + distance * "
            + "(cos(pitch) sin(yaw), sin(pitch), cos(pitch) cos(yaw)); yaw 0 = camera on +Z looking -Z. "
            + "Models face -Z (right hand +X), so their front is yaw 180. Units = model space (as part/bone "
            + "tools report) while model_transform_identity is true.";

    /** The other camera tools return the same state; the conventions are spelled out once. */
    private static final String SEE_GET = " Returns the camera state (fields and axes: viewport_camera_get).";

    private final ViewportCaptureService capture;
    private final ViewportViewService view;
    private final ObjectMapper mapper;
    /** The tab previews by name ("animation", "animgraph"), for capture and the Eyes view; null = none. */
    private final java.util.function.Function<String, PreviewViewport> previews;

    public ViewportToolDefinitions(ViewportCaptureService capture, ViewportViewService view, ObjectMapper mapper) {
        this(capture, view, mapper, null);
    }

    public ViewportToolDefinitions(ViewportCaptureService capture, ViewportViewService view, ObjectMapper mapper,
                                   java.util.function.Function<String, PreviewViewport> previews) {
        this.capture = capture;
        this.view = view;
        this.mapper = mapper;
        this.previews = previews;
    }

    public void registerAll(McpToolRegistry registry) {
        registry.register(new McpTool(
                "viewport_capture",
                "Capture the 3D viewport's last rendered frame (current camera view) as a PNG image - "
                        + "use it to visually verify the model between edits. Downscaled so the longest "
                        + "side is max_size (default 1024, range 64-2048); the source resolution is "
                        + "capped by the on-screen viewport panel size. Aim the camera first with "
                        + "viewport_camera_* (scene) or viewport_preview (tabs). view: scene, animation or "
                        + "animgraph. Tabs: width/height = render size; frames (indices) or times (s) = one "
                        + "labelled contact sheet of those clip frames.",
                captureSchema(),
                this::capture));

        registry.register(new McpTool(
                "viewport_preview",
                "A tab preview's own orbit camera (not the Scene's) and display; omitted fields kept, view "
                        + "only. yaw/pitch as viewport_camera_set (front = yaw 180); frame re-centres first. "
                        + "animation only: hide_parts / hide_groups replace the hidden sets ([] = none). Returns "
                        + "the state plus parts, groups, time, duration, fps.",
                McpSchema.of(mapper)
                        .enumStr("view", "Tab preview", "animation", "animgraph")
                        .vec3("target", "Orbit centre [x,y,z]")
                        .num("distance", "0.05-80")
                        .num("yaw", "Degrees")
                        .num("pitch", "Degrees")
                        .bool("frame", "Re-centre")
                        .strArray("hide_parts", "Part names/ids")
                        .strArray("hide_groups", "Vertex groups")
                        .bool("mesh", "Mesh")
                        .bool("skeleton", "Skeleton")
                        .required("view")
                        .build(),
                args -> previewView(args)));

        registry.register(new McpTool(
                "viewport_eyes",
                "First person from the character's eyes in a tab preview (arms only, engine lens). yaw +left, "
                        + "pitch +up; omitted fields kept. View only; see viewport_capture {view}.",
                McpSchema.of(mapper)
                        .enumStr("view", "Tab preview", "animation", "animgraph")
                        .bool("enabled", "On/off")
                        .num("yaw", "Degrees")
                        .num("pitch", "Degrees, -89..89")
                        .num("fov", "20-120 (70)")
                        .bool("arms_follow_look", "Default true")
                        .required("view")
                        .build(),
                args -> eyes(args)));

        registry.register(new McpTool(
                "viewport_held",
                "Item in the character's hand in a tab preview (Eyes view too), on its game grip. item: "
                        + "\"provider:id\" or id, \"\" = empty; omitted = read. list:true adds every holdable id.",
                McpSchema.of(mapper)
                        .enumStr("view", "Tab preview", "animation", "animgraph")
                        .str("item", "Item id")
                        .bool("list", "Add items")
                        .required("view")
                        .build(),
                args -> held(args)));

        registry.register(new McpTool(
                "viewport_camera_get",
                "Current viewport camera (read-only)." + CAMERA_STATE,
                McpSchema.of(mapper).build(),
                args -> view.getCamera()));

        registry.register(new McpTool(
                "viewport_camera_set",
                "Move the viewport camera; omitted fields keep their value. Snaps at once (the next "
                        + "viewport_capture shows it); view only, no undo. eye [x,y,z] = put the camera there "
                        + "looking at target (replaces distance/yaw/pitch). Clamped like the UI: distance "
                        + "0.05-100, pitch -89..89, fov 10-120; 'clamped' lists adjusted fields." + SEE_GET,
                McpSchema.of(mapper)
                        .vec3("target", "Orbit centre [x,y,z]")
                        .num("distance", "Eye-to-target distance")
                        .num("yaw", "Degrees")
                        .num("pitch", "Degrees, + looks down from above")
                        .num("fov", "Vertical field of view, degrees")
                        .vec3("eye", "Camera position [x,y,z]; aims at target")
                        .build(),
                args -> view.setCamera(new ViewportViewService.CameraChange(
                        optVec3(args, "target"), optFloatBoxed(args, "distance"), optFloatBoxed(args, "yaw"),
                        optFloatBoxed(args, "pitch"), optFloatBoxed(args, "fov"), optVec3(args, "eye")))));

        registry.register(new McpTool(
                "viewport_camera_frame",
                "Aim the camera so a subject fills the view (no subject = all visible parts). Subjects unite: "
                        + "parts (ids or names), bone (its head-tail segment), box_min+box_max, point+radius. "
                        + "Direction: view preset (side of the model seen: front=yaw 180, back=0, right=90, "
                        + "left=270, top/bottom=pitch +-89, three_quarter=front-right above) or yaw/pitch "
                        + "(override the preset), else the current angles. margin scales the fit (default "
                        + "1.15; < 1 crops in). Adds 'framed' {center, radius, min, max}; snaps, view only."
                        + SEE_GET,
                McpSchema.of(mapper)
                        .strArray("parts", "Part ids or names")
                        .str("bone", "Bone id or name")
                        .vec3("box_min", "Box min corner [x,y,z]")
                        .vec3("box_max", "Box max corner [x,y,z]")
                        .vec3("point", "Point [x,y,z]")
                        .num("radius", "Radius around point (default 0.25)")
                        .enumStr("view", "View preset", ViewportCameraFraming.PRESETS.toArray(String[]::new))
                        .num("yaw", "Degrees")
                        .num("pitch", "Degrees")
                        .num("margin", "Fit factor 0.1-50 (default 1.15)")
                        .build(),
                args -> view.frame(new ViewportViewService.FrameRequest(
                        partsArg(args), optString(args, "bone"), optVec3(args, "box_min"),
                        optVec3(args, "box_max"), optVec3(args, "point"), optFloatBoxed(args, "radius"),
                        optString(args, "view"), optFloatBoxed(args, "yaw"), optFloatBoxed(args, "pitch"),
                        optFloatBoxed(args, "margin")))));

        registry.register(new McpTool(
                "viewport_camera_reset",
                "Reset the camera to its default orbit (the Camera pane's Reset; fov kept), snapped at once."
                        + SEE_GET,
                McpSchema.of(mapper).build(),
                args -> view.resetCamera()));

        registry.register(new McpTool(
                "viewport_gizmo",
                "Show/hide the transform gizmo and set its mode; omitted fields keep their value. View only "
                        + "(no undo); visible:false keeps it out of viewport_capture. Axes are always world "
                        + "(no local/world option). In auto_show_on_select display mode a later selection "
                        + "change shows/hides it again, like Ctrl+T. Returns {visible, mode, uniform_scale, "
                        + "space, display_mode}.",
                McpSchema.of(mapper)
                        .bool("visible", "Show (true) or hide (false)")
                        .enumStr("mode", "Gizmo mode", "translate", "rotate", "scale")
                        .bool("uniform_scale", "Scale mode drags all axes together")
                        .build(),
                args -> view.gizmo(optBool(args, "visible"), optString(args, "mode"),
                        optBool(args, "uniform_scale"))));

        registry.register(new McpTool(
                "viewport_debug_draw",
                "Mark places over the scene viewport's model with lines, points, boxes, spheres, circles or a "
                        + "camera's volume (viewport_capture shows them); space as viewport_camera_get. View only, "
                        + "never saved. Returns {lines}.",
                DebugShapes.schema(mapper),
                args -> view.debugDraw(DebugShapes.read(args.get("shapes")),
                        Boolean.TRUE.equals(optBool(args, "clear")))));
    }

    /** viewport_held on the GL thread. */
    private Object held(JsonNode args) {
        String name = optString(args, "view");
        PreviewViewport preview = previews == null || name == null ? null : previews.apply(name);
        if (preview == null) throw new IllegalArgumentException("view must be animation or animgraph");
        boolean set = args.has("item");
        String item = set && !args.get("item").isNull() ? args.get("item").asText() : null;
        boolean list = Boolean.TRUE.equals(optBool(args, "list"));
        try {
            return com.openmason.main.systems.threading.MainThreadExecutor.submit(
                    () -> preview.held(set, item, list)).get(10, java.util.concurrent.TimeUnit.SECONDS);
        } catch (java.util.concurrent.ExecutionException e) {
            if (e.getCause() instanceof RuntimeException re) throw re;
            throw new RuntimeException(e.getCause());
        } catch (Exception e) {
            throw new RuntimeException("viewport_held: " + e.getMessage(), e);
        }
    }

    private JsonNode captureSchema() {
        return McpSchema.of(mapper)
                .intg("max_size", "Longest-side pixel cap, 64-2048 (default 1024)")
                .enumStr("view", "Default scene", "scene", "animation", "animgraph")
                .intg("width", "Tab render width")
                .intg("height", "Tab render height")
                .intArr("frames", "Sheet frame indices")
                .arr("times", "number", "Sheet times (s)")
                .intg("columns", "Sheet columns")
                .build();
    }

    /** viewport_capture: one frame, or a contact sheet of a tab preview's frames. */
    private Object capture(JsonNode args) {
        int maxSize = optInt(args, "max_size", ViewportCaptureService.DEFAULT_MAX_SIZE);
        String view = optString(args, "view");
        int width = Math.max(0, Math.min(2048, optInt(args, "width", 0)));
        int height = Math.max(0, Math.min(2048, optInt(args, "height", 0)));
        float[] times = McpArgs.optFloatArray(args, "times");
        int[] frames = McpArgs.optIntArray(args, "frames");
        if (times != null || frames != null) {
            return capture.captureSheet(maxSize, view, times, frames, optInt(args, "columns", 0), width, height);
        }
        if (width > 0 || height > 0) return capture.capturePreview(maxSize, view, width, height);
        return capture.capture(maxSize, view);
    }

    /** viewport_preview on the GL thread. */
    private Object previewView(JsonNode args) {
        String name = optString(args, "view");
        PreviewViewport preview = previews == null || name == null ? null : previews.apply(name);
        if (preview == null) throw new IllegalArgumentException("view must be animation or animgraph");
        org.joml.Vector3f t = optVec3(args, "target");
        PreviewViewport.ViewRequest request = new PreviewViewport.ViewRequest(
                t == null ? null : new float[] {t.x, t.y, t.z}, optFloatBoxed(args, "distance"),
                optFloatBoxed(args, "yaw"), optFloatBoxed(args, "pitch"),
                Boolean.TRUE.equals(optBool(args, "frame")),
                args.has("hide_parts") ? optStringList(args, "hide_parts") : null,
                args.has("hide_groups") ? optStringList(args, "hide_groups") : null,
                optBool(args, "mesh"), optBool(args, "skeleton"));
        try {
            return com.openmason.main.systems.threading.MainThreadExecutor.submit(() -> preview.view(request))
                    .get(10, java.util.concurrent.TimeUnit.SECONDS);
        } catch (java.util.concurrent.ExecutionException e) {
            if (e.getCause() instanceof RuntimeException re) throw re;
            throw new RuntimeException(e.getCause());
        } catch (Exception e) {
            throw new RuntimeException("viewport_preview: " + e.getMessage(), e);
        }
    }

    /** viewport_eyes on the GL thread. */
    private Object eyes(JsonNode args) {
        String name = optString(args, "view");
        PreviewViewport preview = previews == null || name == null ? null : previews.apply(name);
        if (preview == null) throw new IllegalArgumentException("view must be animation or animgraph");
        Boolean enabled = optBool(args, "enabled");
        Float yaw = optFloat(args, "yaw"), pitch = optFloat(args, "pitch"), fov = optFloat(args, "fov");
        Boolean follow = optBool(args, "arms_follow_look");
        boolean reset = Boolean.TRUE.equals(optBool(args, "reset"));
        try {
            return com.openmason.main.systems.threading.MainThreadExecutor.submit(
                    () -> preview.eyes(enabled, yaw, pitch, fov, follow, reset)).get(10, java.util.concurrent.TimeUnit.SECONDS);
        } catch (java.util.concurrent.ExecutionException e) {
            if (e.getCause() instanceof RuntimeException re) throw re;
            throw new RuntimeException(e.getCause());
        } catch (Exception e) {
            throw new RuntimeException("viewport_eyes: " + e.getMessage(), e);
        }
    }

    /** Optional number; null when absent. */
    private static Float optFloat(JsonNode args, String key) {
        JsonNode n = args.get(key);
        if (n == null || n.isNull()) return null;
        if (!n.isNumber()) throw new IllegalArgumentException(key + " must be a number");
        return (float) n.asDouble();
    }

    /** {@code parts} as a string array; a lone string is accepted as one part. */
    private static List<String> partsArg(JsonNode args) {
        JsonNode n = args.get("parts");
        if (n != null && n.isTextual()) {
            return n.asText().isBlank() ? List.of() : List.of(n.asText());
        }
        return optStringList(args, "parts");
    }

    /** Optional boolean; null when absent. */
    private static Boolean optBool(JsonNode args, String key) {
        JsonNode n = args.get(key);
        if (n == null || n.isNull()) return null;
        if (!n.isBoolean()) throw new IllegalArgumentException(key + " must be true or false");
        return n.asBoolean();
    }
}
