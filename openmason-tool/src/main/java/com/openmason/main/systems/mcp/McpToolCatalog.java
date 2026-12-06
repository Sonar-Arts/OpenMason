package com.openmason.main.systems.mcp;

import com.fasterxml.jackson.core.JsonProcessingException;
import com.fasterxml.jackson.databind.JsonNode;
import com.fasterxml.jackson.databind.ObjectMapper;
import com.openmason.engine.toolcatalog.ToolCatalog;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.util.List;
import java.util.Set;

/**
 * The server's tool catalog (#176): hands the registry's groups to the native catalog (Cenda
 * {@code ct_*}, {@link ToolCatalog}), which decides what each session lists and answers the catalog
 * tools ({@code tool_catalog}, {@code tool_search}, {@code tools_enable}, {@code tools_disable},
 * {@code tool_call}). This class only names the core groups and profiles and converts JSON text.
 */
public final class McpToolCatalog implements AutoCloseable {

    private static final Logger logger = LoggerFactory.getLogger(McpToolCatalog.class);

    /** Groups every session lists: orientation, projects and the knowledge packs. */
    public static final Set<String> CORE_GROUPS = Set.of("core.meta", "core.projects", "core.knowledge");

    /** A named set of groups enabled together ({@code tools_enable {groups:[name]}}). */
    public record Profile(String name, String summary, List<String> groups) {
    }

    /** The built-in profiles; groups a profile names that are not registered are skipped. */
    public static final List<Profile> PROFILES = List.of(
            new Profile("modeling", "Build and edit a model: parts, geometry, files, face textures, scripts",
                    List.of("core.model", "core.model-files", "core.inspection", "core.viewport", "scripting.run",
                            "texture.faces")),
            new Profile("texturing", "Paint textures: the texture editor and per-face model textures",
                    List.of("texture.editor", "texture.faces", "core.viewport")),
            new Profile("rigging", "Rig a model: bones, skin weights, sockets, character mapping",
                    List.of("core.bones", "core.skin", "core.attachments", "character", "core.viewport")),
            new Profile("animating", "Animate: clips, animation graphs, character, previews",
                    List.of("animation", "animgraph", "character", "core.viewport")),
            new Profile("scenes", "Lay out scenes of model instances",
                    List.of("core.scene", "core.viewport")));

    private final ToolCatalog catalog;
    private final ObjectMapper mapper;

    private McpToolCatalog(ToolCatalog catalog, ObjectMapper mapper) {
        this.catalog = catalog;
        this.mapper = mapper;
    }

    /**
     * The catalog of {@code registry}'s groups, or {@code null} when the native library is unavailable
     * (the server then lists every tool, as it did before #176).
     */
    public static McpToolCatalog build(McpToolRegistry registry, ObjectMapper mapper) {
        if (!ToolCatalog.isAvailable()) {
            logger.warn("Native tool catalog unavailable: the MCP server lists every tool up front");
            return null;
        }
        ToolCatalog catalog = ToolCatalog.create();
        try {
            for (McpToolRegistry.Group group : registry.groups()) {
                catalog.addGroup(group.id(), group.summary(), CORE_GROUPS.contains(group.id()));
                for (McpTool tool : group.tools()) {
                    catalog.addTool(group.id(), tool.name(), tool.description(),
                            mapper.writeValueAsString(tool.inputSchema()));
                }
            }
            for (Profile profile : PROFILES) {
                catalog.addProfile(profile.name(), profile.summary(), String.join(",", profile.groups()));
            }
            catalog.seal();
            return new McpToolCatalog(catalog, mapper);
        } catch (JsonProcessingException | RuntimeException e) {
            catalog.close();
            logger.error("Could not build the tool catalog: the MCP server lists every tool up front", e);
            return null;
        }
    }

    /** The native catalog (byte costs, counts). */
    public ToolCatalog catalog() {
        return catalog;
    }

    /** Makes sure {@code session} exists; a new one starts with {@code preset} enabled. */
    public void openSession(String session, String preset) {
        catalog.openSession(session, preset);
    }

    public void closeSession(String session) {
        catalog.closeSession(session);
    }

    /** The {@code tools/list} result of a session. */
    public JsonNode toolsList(String session) throws JsonProcessingException {
        return mapper.readTree(catalog.toolsList(session));
    }

    /** True for the catalog's own tools. */
    public boolean isCatalogTool(String name) {
        return catalog.isMeta(name);
    }

    /** Runs one of the catalog's tools other than {@code tool_call}. */
    public ToolCatalog.MetaResult call(String session, String name, JsonNode arguments) throws JsonProcessingException {
        return catalog.metaCall(session, name, arguments == null ? null : mapper.writeValueAsString(arguments));
    }

    /** Resolves {@code tool_call}'s arguments to {@code {name, arguments}} of the tool to run. */
    public JsonNode resolveCall(JsonNode arguments) throws JsonProcessingException {
        return mapper.readTree(catalog.resolveCall(mapper.writeValueAsString(arguments)));
    }

    @Override
    public void close() {
        catalog.close();
    }
}
