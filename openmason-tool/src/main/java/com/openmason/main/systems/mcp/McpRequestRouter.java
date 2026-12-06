package com.openmason.main.systems.mcp;

import com.fasterxml.jackson.databind.JsonNode;
import com.fasterxml.jackson.databind.ObjectMapper;
import com.fasterxml.jackson.databind.node.ObjectNode;
import com.openmason.engine.toolcatalog.ToolCatalog;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.UUID;

/**
 * Routes JSON-RPC method calls for the MCP protocol surface.
 *
 * <p>Implemented methods:
 * <ul>
 *   <li>{@code initialize} — handshake, declares server capabilities, opens a session</li>
 *   <li>{@code tools/list} — the tools the session lists: with a {@link McpToolCatalog} (#176) the core
 *       groups, the catalog tools and the groups the session enabled; without one, every tool</li>
 *   <li>{@code tools/call} — invokes a tool by name with arguments (any registered tool, listed or
 *       not; the catalog tools are answered by the catalog)</li>
 *   <li>{@code ping} — liveness check</li>
 *   <li>{@code notifications/initialized} — no-op acknowledgment</li>
 * </ul>
 */
public final class McpRequestRouter {

    private static final Logger logger = LoggerFactory.getLogger(McpRequestRouter.class);
    private static final String PROTOCOL_VERSION = "2024-11-05";
    private static final String SERVER_NAME = "open-mason";
    private static final String SERVER_VERSION = "1.0";

    /** Pointer the LLM reads before anything else — kept to two sentences. */
    private static final String INSTRUCTIONS =
            "Call model_summary to orient yourself and describe_api for conventions, "
                    + "the Python om cheatsheet, and workflow recipes. Prefer run_python_script "
                    + "or run_model_ops for multi-step edits (one call, one undo entry, atomic); "
                    + "single-op tools are for inspection and small tweaks.";

    /** Retired tool names → what replaced them, so post-rename calls self-heal. */
    private static final Map<String, String> RETIRED_TOOLS = Map.ofEntries(
            Map.entry("get_model_info", "use model_summary"),
            Map.entry("get_selection", "use model_summary (selection field)"),
            Map.entry("focus_camera_on", "use select_part (identical behavior)"),
            Map.entry("set_part_transform", "merged into part_transform"),
            Map.entry("translate_part", "merged into part_transform (translate field)"),
            Map.entry("rotate_part", "merged into part_transform (rotate field)"),
            Map.entry("scale_part", "merged into part_transform (scale_by field)"),
            Map.entry("list_part_vertices", "merged into part_mesh (include:[\"vertices\"])"),
            Map.entry("list_part_edges", "merged into part_mesh (include:[\"edges\"])"),
            Map.entry("list_part_faces", "merged into part_mesh (include:[\"faces\"])"),
            Map.entry("move_vertex", "merged into part_move (element:\"vertex\")"),
            Map.entry("move_edge", "merged into part_move (element:\"edge\")"),
            Map.entry("move_face", "merged into part_move (element:\"face\")"),
            Map.entry("model_undo", "use undo (domain defaults to model)"),
            Map.entry("model_redo", "use redo (domain defaults to model)"),
            Map.entry("tex_get_pixel", "use tex_get_region with w=h=1"),
            Map.entry("tex_set_pixel", "use tex_set_pixels with one entry"),
            Map.entry("tex_fill_canvas", "merged into tex_fill (omit rect)"),
            Map.entry("tex_clear_canvas", "use tex_fill with color [0,0,0,0]"),
            Map.entry("tex_fill_rect", "merged into tex_fill (rect field)"),
            Map.entry("tex_set_active_layer", "use tex_layer_set (active:true)"),
            Map.entry("tex_set_layer_visibility", "use tex_layer_set (visible field)"),
            Map.entry("tex_rename_layer", "use tex_layer_set (name field)"),
            Map.entry("tex_undo", "use undo with domain:\"texture\""),
            Map.entry("tex_redo", "use redo with domain:\"texture\""),
            Map.entry("tex_draw_rect", "use tex_rect"),
            Map.entry("tex_draw_line", "use tex_line"),
            Map.entry("tex_flood_fill", "use tex_flood"),
            Map.entry("tex_apply_noise", "use tex_noise"),
            Map.entry("tex_add_layer", "use tex_layer_add"),
            Map.entry("tex_remove_layer", "use tex_layer_remove"),
            Map.entry("tex_set_layer", "use tex_layer_set"),
            Map.entry("model_face_get_info", "use model_face_list_textures with face_ids + detail:true"),
            Map.entry("model_face_get_pixel", "use model_face_get_region with w=h=1"),
            Map.entry("model_face_set_pixel", "use model_face_set_pixels with one entry"),
            Map.entry("model_face_clear", "use model_face_fill with color [0,0,0,0]"),
            Map.entry("model_face_fill_rect", "merged into model_face_fill (rect field)"),
            Map.entry("model_face_create_texture", "use model_face_create_textures (works for one face)"),
            Map.entry("model_face_open", "sessions retired — model_face_set_pixels/model_face_fill apply directly; multi-step painting: om.tex via run_python_script"),
            Map.entry("model_face_commit", "sessions retired — edits apply immediately, one undo step per call"),
            Map.entry("model_face_discard", "sessions retired — edits apply immediately; use undo (model domain) to revert"),
            Map.entry("model_face_list_sessions", "sessions retired — there is no session state"),
            Map.entry("tex_close_editor", "the texture editor is multi-document — tex_close_document closes one "
                    + "document tab (face tabs flush + save the model); the editor itself is only closed by the user"),
            Map.entry("model_face_draw_rect", "script it: om.tex.of(part, face).rect(x,y,w,h,color) via run_python_script"),
            Map.entry("model_face_draw_line", "script it: om.tex.of(part, face).line(x0,y0,x1,y1,color) via run_python_script"),
            Map.entry("model_face_flood_fill", "script it: om.tex.of(part, face).flood(x,y,color) via run_python_script"),
            Map.entry("bone_get_skeleton_info", "use model_summary"),
            Map.entry("bone_get_selected", "use model_summary"),
            Map.entry("bone_get_head_world", "use bone_get (includes world head/tail)"),
            Map.entry("bone_get_tail_world", "use bone_get (includes world head/tail)"),
            Map.entry("bone_undo", "use undo with domain:\"bone\""),
            Map.entry("bone_redo", "use redo with domain:\"bone\""),
            Map.entry("attach_get_info", "use model_summary"),
            Map.entry("attach_get_selected", "use model_summary"),
            Map.entry("attach_undo", "use undo with domain:\"attach\""),
            Map.entry("attach_redo", "use redo with domain:\"attach\""),
            // #165: the anim_* tools author through the Animation tab's native session.
            Map.entry("anim_open_editor", "use anim_new (model) or anim_open (an .omanim)"),
            Map.entry("anim_load", "use anim_open"),
            Map.entry("anim_new_clip", "use anim_new"),
            Map.entry("anim_list_tracks", "use anim_get_info"),
            Map.entry("anim_list_keyframes", "use anim_get_info (key times) or anim_get_pose with layer (values)"),
            Map.entry("anim_get_keyframe", "use anim_get_pose with layer"),
            Map.entry("anim_apply_pose", "use anim_get_pose"),
            Map.entry("anim_set_clip", "use anim_edit with op:\"header\""),
            Map.entry("anim_set_layer", "use anim_edit with op:\"clip_layer\""),
            Map.entry("anim_insert_keyframe", "use anim_edit with op:\"key\""),
            Map.entry("anim_edit_keyframe", "use anim_edit with op:\"key\""),
            Map.entry("anim_delete_keyframe", "use anim_edit with op:\"remove_keys\""),
            Map.entry("anim_delete_track", "use anim_edit with op:\"track\""),
            Map.entry("anim_play", "use anim_transport with action:\"play\""),
            Map.entry("anim_pause", "use anim_transport with action:\"pause\""),
            Map.entry("anim_stop", "use anim_transport with action:\"pause\""),
            Map.entry("anim_set_playhead", "use anim_transport with action:\"seek\" + time"),
            Map.entry("anim_save_as", "use anim_save with path"),
            Map.entry("anim_undo", "use undo with domain:\"anim\""),
            Map.entry("anim_redo", "use redo with domain:\"anim\""));

    /** Versions this server speaks, newest first; a client asking for another one gets the newest. */
    private static final List<String> PROTOCOL_VERSIONS = List.of("2025-06-18", "2025-03-26", PROTOCOL_VERSION);

    /** Added to the instructions when only the core tools are listed up front (#176). */
    private static final String CATALOG_INSTRUCTIONS =
            " Only core tools are listed up front: tool_catalog shows the other groups, tools_enable lists a "
                    + "group's tools, tool_search + tool_call reaches any single tool.";

    /**
     * Groups / profiles every new session starts with ({@code -Dopenmason.mcp.tools=all} lists the whole
     * surface up front, as before #176); a client can ask for its own with {@code /mcp?tools=...}.
     */
    static final String DEFAULT_PRESET_PROPERTY = "openmason.mcp.tools";

    /**
     * What handling one request produced.
     *
     * @param response         the JSON-RPC response, {@code null} for a notification
     * @param toolsListChanged the session's {@code tools/list} changed: the transport tells the client
     *                         ({@code notifications/tools/list_changed})
     * @param openedSession    the id of the session {@code initialize} opened, else {@code null}
     */
    public record Outcome(McpJsonRpc.Response response, boolean toolsListChanged, String openedSession) {
    }

    private final McpToolRegistry registry;
    private final ObjectMapper mapper;
    private final McpToolCatalog catalog;

    /** A router that lists every tool (no catalog): hand-built registries, the native library missing. */
    public McpRequestRouter(McpToolRegistry registry, ObjectMapper mapper) {
        this(registry, mapper, null);
    }

    /** With {@code catalog} (may be null) sessions list the core tools and load the rest on demand (#176). */
    public McpRequestRouter(McpToolRegistry registry, ObjectMapper mapper, McpToolCatalog catalog) {
        this.registry = registry;
        this.mapper = mapper;
        this.catalog = catalog;
    }

    /** True when sessions can change what they list, so the transport should carry list-changed notifications. */
    public boolean listsOnDemand() {
        return catalog != null;
    }

    /** Forgets a session's enabled groups (the client ended it). */
    public void closeSession(String session) {
        if (catalog != null && session != null && !session.isBlank()) {
            catalog.closeSession(session);
        }
    }

    /** Handles a request of the default session. */
    public McpJsonRpc.Response handle(McpJsonRpc.Request request) {
        return route(request, null, null).response();
    }

    /**
     * Handles a request of {@code session} (the transport's session id; null = the default session).
     * {@code preset} (may be null) names the groups / profiles a session opened by {@code initialize}
     * starts with.
     */
    public Outcome route(McpJsonRpc.Request request, String session, String preset) {
        if (request == null || !"2.0".equals(request.jsonrpc())) {
            return plain(McpJsonRpc.Response.fail(request != null ? request.id() : null,
                    McpJsonRpc.INVALID_REQUEST, "Invalid JSON-RPC envelope"));
        }

        String method = request.method();
        if (method == null) {
            return plain(McpJsonRpc.Response.fail(request.id(),
                    McpJsonRpc.INVALID_REQUEST, "Missing method"));
        }

        try {
            switch (method) {
                case "initialize": {
                    String opened = null;
                    if (catalog != null) {
                        opened = UUID.randomUUID().toString();
                        catalog.openSession(opened, presetOr(preset));
                    }
                    return new Outcome(McpJsonRpc.Response.ok(request.id(), buildInitializeResult(request.params())),
                            false, opened);
                }
                case "tools/list":
                    return plain(McpJsonRpc.Response.ok(request.id(), buildToolsList(session)));
                case "tools/call": {
                    boolean[] listChanged = new boolean[1];
                    Map<String, Object> result = invokeTool(request.params(), session, listChanged);
                    return new Outcome(McpJsonRpc.Response.ok(request.id(), result), listChanged[0], null);
                }
                case "ping":
                    return plain(McpJsonRpc.Response.ok(request.id(), Map.of()));
                default:
                    if (method.startsWith("notifications/")) {
                        return plain(null); // notification: no response
                    }
                    return plain(McpJsonRpc.Response.fail(request.id(),
                            McpJsonRpc.METHOD_NOT_FOUND, "Method not found: " + method));
            }
        } catch (IllegalArgumentException e) {
            return plain(McpJsonRpc.Response.fail(request.id(), McpJsonRpc.INVALID_PARAMS, e.getMessage()));
        } catch (Exception e) {
            logger.error("MCP method '{}' failed", method, e);
            return plain(McpJsonRpc.Response.fail(request.id(),
                    McpJsonRpc.INTERNAL_ERROR, e.getClass().getSimpleName() + ": " + e.getMessage()));
        }
    }

    private static Outcome plain(McpJsonRpc.Response response) {
        return new Outcome(response, false, null);
    }

    private static String presetOr(String preset) {
        return preset != null && !preset.isBlank() ? preset : System.getProperty(DEFAULT_PRESET_PROPERTY);
    }

    private Map<String, Object> buildInitializeResult(JsonNode params) {
        Map<String, Object> capabilities = new LinkedHashMap<>();
        capabilities.put("tools", Map.of("listChanged", catalog != null));

        Map<String, Object> serverInfo = new LinkedHashMap<>();
        serverInfo.put("name", SERVER_NAME);
        serverInfo.put("version", SERVER_VERSION);

        String wanted = params != null ? params.path("protocolVersion").asText(null) : null;
        Map<String, Object> result = new LinkedHashMap<>();
        result.put("protocolVersion", wanted == null ? PROTOCOL_VERSION
                : PROTOCOL_VERSIONS.contains(wanted) ? wanted : PROTOCOL_VERSIONS.get(0));
        result.put("capabilities", capabilities);
        result.put("serverInfo", serverInfo);
        result.put("instructions", catalog != null ? INSTRUCTIONS + CATALOG_INSTRUCTIONS : INSTRUCTIONS);
        return result;
    }

    private Object buildToolsList(String session) throws Exception {
        if (catalog != null) {
            // A session the server never opened (no initialize, or an id from before a restart) opens here.
            catalog.openSession(session, presetOr(null));
            return catalog.toolsList(session);
        }
        List<Map<String, Object>> entries = new ArrayList<>();
        for (McpTool tool : registry.all()) {
            Map<String, Object> entry = new LinkedHashMap<>();
            entry.put("name", tool.name());
            entry.put("description", tool.description());
            entry.put("inputSchema", tool.inputSchema());
            entries.add(entry);
        }
        return Map.of("tools", entries);
    }

    private Map<String, Object> invokeTool(JsonNode params, String session, boolean[] listChanged) throws Exception {
        if (params == null || !params.isObject()) {
            throw new IllegalArgumentException("tools/call requires a params object");
        }
        String name = params.path("name").asText(null);
        if (name == null || name.isBlank()) {
            throw new IllegalArgumentException("tools/call requires a 'name' string");
        }
        JsonNode arguments = params.has("arguments") && !params.get("arguments").isNull() ? params.get("arguments")
                : mapper.createObjectNode();

        if (catalog != null && catalog.isCatalogTool(name)) {
            catalog.openSession(session, presetOr(null));
            try {
                if (!"tool_call".equals(name)) {
                    ToolCatalog.MetaResult result = catalog.call(session, name, arguments);
                    listChanged[0] = result.listChanged();
                    return textContent(result.json());
                }
                JsonNode target = catalog.resolveCall(arguments);
                name = target.path("name").asText();
                arguments = target.path("arguments");
            } catch (ToolCatalog.CallException e) {
                String retired = e.kind() == ToolCatalog.Kind.UNKNOWN
                        ? RETIRED_TOOLS.get(arguments.path("name").asText("")) : null;
                return errorContent(retired != null
                        ? "Tool '" + arguments.path("name").asText() + "' was retired: " + retired : e.getMessage());
            }
        }

        // Any registered tool runs, listed in this session or not: listing only decides what the model sees.
        McpTool tool = registry.get(name);
        if (tool == null) {
            String hint = RETIRED_TOOLS.get(name);
            throw new IllegalArgumentException(hint != null
                    ? "Tool '" + name + "' was retired: " + hint
                    : catalog != null ? "Unknown tool: " + name + " (find tools with tool_search)"
                    : "Unknown tool: " + name);
        }

        Object result;
        try {
            result = tool.handler().call(arguments);
        } catch (IllegalArgumentException e) {
            return errorContent(e.getMessage());
        } catch (Exception e) {
            logger.warn("Tool '{}' threw", name, e);
            return errorContent(e.getClass().getSimpleName() + ": " + e.getMessage());
        }

        if (result instanceof McpImageWithData both) {
            ObjectNode image = mapper.createObjectNode();
            image.put("type", "image");
            image.put("data", both.image().base64Data());
            image.put("mimeType", both.image().mimeType());
            ObjectNode data = mapper.createObjectNode();
            data.put("type", "text");
            data.put("text", mapper.writeValueAsString(both.data()));
            Map<String, Object> response = new LinkedHashMap<>();
            response.put("content", List.of(image, data));
            response.put("isError", false);
            return response;
        }
        ObjectNode content;
        if (result instanceof McpImageContent img) {
            content = mapper.createObjectNode();
            content.put("type", "image");
            content.put("data", img.base64Data());
            content.put("mimeType", img.mimeType());
        } else if (result instanceof String s) {
            // Raw text (markdown guides etc.) — no JSON quoting/escaping overhead.
            return textContent(s);
        } else {
            return textContent(mapper.writeValueAsString(result));
        }

        Map<String, Object> response = new LinkedHashMap<>();
        response.put("content", List.of(content));
        response.put("isError", false);
        return response;
    }

    private Map<String, Object> textContent(String text) {
        ObjectNode content = mapper.createObjectNode();
        content.put("type", "text");
        content.put("text", text);

        Map<String, Object> response = new LinkedHashMap<>();
        response.put("content", List.of(content));
        response.put("isError", false);
        return response;
    }

    private Map<String, Object> errorContent(String message) {
        ObjectNode text = mapper.createObjectNode();
        text.put("type", "text");
        text.put("text", message);

        Map<String, Object> response = new LinkedHashMap<>();
        response.put("content", List.of(text));
        response.put("isError", true);
        return response;
    }
}
