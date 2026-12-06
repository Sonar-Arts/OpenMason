package com.openmason.main.systems.mcp;

import com.fasterxml.jackson.annotation.JsonInclude;
import com.fasterxml.jackson.databind.JsonNode;
import com.fasterxml.jackson.databind.ObjectMapper;
import com.fasterxml.jackson.databind.node.ObjectNode;
import com.openmason.engine.toolcatalog.ToolCatalog;
import org.junit.jupiter.api.AfterEach;
import org.junit.jupiter.api.BeforeEach;
import org.junit.jupiter.api.Test;

import java.util.ArrayList;
import java.util.List;
import java.util.Map;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertFalse;
import static org.junit.jupiter.api.Assertions.assertNotEquals;
import static org.junit.jupiter.api.Assertions.assertNotNull;
import static org.junit.jupiter.api.Assertions.assertNull;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/**
 * Progressive tool loading through the router (#176): a session lists the core set, enables groups
 * (the outcome asks the transport to notify), reaches any tool through {@code tool_call}, and
 * existing tools answer exactly as before.
 */
class McpToolCatalogRoutingTest {

    private final ObjectMapper mapper = new ObjectMapper()
            .setSerializationInclusion(JsonInclude.Include.NON_NULL);
    private McpToolCatalog catalog;
    private McpRequestRouter router;
    private final List<JsonNode> painted = new ArrayList<>();

    @BeforeEach
    void setUp() {
        assumeTrue(ToolCatalog.isAvailable(), "native tool catalog unavailable");
        McpToolRegistry registry = new McpToolRegistry();
        registry.beginGroup("core.meta", "Orientation");
        registry.register(new McpTool("model_summary", "Digest of the open model.",
                McpSchema.of(mapper).build(), args -> Map.of("parts", 3)));
        registry.beginGroup("texture.faces", "Paint face textures");
        registry.register(new McpTool("model_face_fill", "Fill a face texture with one colour.",
                McpSchema.of(mapper).str("part", "Part").rgba("color", "RGBA").required("part", "color").build(),
                args -> {
                    painted.add(args);
                    return Map.of("filled", args.path("part").asText());
                }));
        registry.register(new McpTool("model_face_guide", "Markdown notes on face textures.",
                McpSchema.of(mapper).build(), args -> "# Faces"));
        catalog = McpToolCatalog.build(registry, mapper);
        router = new McpRequestRouter(registry, mapper, catalog);
    }

    @AfterEach
    void tearDown() {
        if (catalog != null) {
            catalog.close();
        }
    }

    private McpRequestRouter.Outcome route(String session, String method, JsonNode params) {
        return router.route(new McpJsonRpc.Request("2.0", 1, method, params), session, null);
    }

    private McpRequestRouter.Outcome call(String session, String tool, ObjectNode arguments) {
        ObjectNode params = mapper.createObjectNode().put("name", tool);
        if (arguments != null) {
            params.set("arguments", arguments);
        }
        return route(session, "tools/call", params);
    }

    private JsonNode result(McpRequestRouter.Outcome outcome) {
        assertNull(outcome.response().error(), () -> outcome.response().error().message());
        return mapper.valueToTree(outcome.response().result());
    }

    private String text(McpRequestRouter.Outcome outcome) {
        return result(outcome).path("content").path(0).path("text").asText();
    }

    private List<String> listed(String session) {
        List<String> names = new ArrayList<>();
        result(route(session, "tools/list", null)).path("tools").forEach(t -> names.add(t.path("name").asText()));
        return names;
    }

    @Test
    void initializeOpensASessionAndDeclaresListChanged() {
        ObjectNode params = mapper.createObjectNode().put("protocolVersion", "2025-03-26");
        McpRequestRouter.Outcome first = route(null, "initialize", params);
        McpRequestRouter.Outcome second = route(null, "initialize", params);
        assertNotNull(first.openedSession());
        assertNotEquals(first.openedSession(), second.openedSession());
        JsonNode init = result(first);
        assertTrue(init.path("capabilities").path("tools").path("listChanged").asBoolean());
        assertEquals("2025-03-26", init.path("protocolVersion").asText());
        assertTrue(init.path("instructions").asText().contains("tool_catalog"));
        assertTrue(init.path("instructions").asText().contains("model_summary"));
        // A version this server does not speak gets its newest; none asked keeps the old default.
        assertEquals("2025-06-18", result(route(null, "initialize",
                mapper.createObjectNode().put("protocolVersion", "2099-01-01"))).path("protocolVersion").asText());
        assertEquals("2024-11-05", result(route(null, "initialize", null)).path("protocolVersion").asText());
    }

    @Test
    void aSessionListsTheCoreSetUntilItEnablesAGroup() {
        String a = route(null, "initialize", null).openedSession();
        String b = route(null, "initialize", null).openedSession();
        List<String> core = List.of("tool_catalog", "tool_search", "tools_enable", "tools_disable", "tool_call",
                "model_summary");
        assertEquals(core, listed(a));

        ObjectNode groups = mapper.createObjectNode();
        groups.putArray("groups").add("texture.faces");
        McpRequestRouter.Outcome enabled = call(a, "tools_enable", groups);
        assertTrue(enabled.toolsListChanged(), "the transport must send list_changed");
        assertFalse(result(enabled).path("isError").asBoolean());
        assertTrue(text(enabled).contains("\"added\":[\"texture.faces\"]"));
        assertTrue(listed(a).containsAll(List.of("model_face_fill", "model_face_guide")));
        // Per session: b, the default session and an id the server never saw still list the core set.
        assertEquals(core, listed(b));
        assertEquals(core, listed(null));
        assertEquals(core, listed("from-before-a-restart"));

        assertFalse(call(a, "tools_enable", groups).toolsListChanged(), "nothing changed the second time");
        assertTrue(call(a, "tools_disable", groups).toolsListChanged());
        assertEquals(core, listed(a));

        // The client ended the session: its state is gone.
        call(a, "tools_enable", groups);
        router.closeSession(a);
        assertEquals(core, listed(a));
    }

    @Test
    void catalogToolsAnswerThroughToolsCall() throws Exception {
        JsonNode catalogResult = mapper.readTree(text(call("s", "tool_catalog", null)));
        assertEquals(3, catalogResult.path("groups").size());
        assertEquals("texture.faces", catalogResult.path("groups").path(1).path("id").asText());
        assertFalse(catalogResult.path("groups").path(1).path("listed").asBoolean());

        JsonNode found = mapper.readTree(text(call("s", "tool_search",
                mapper.createObjectNode().put("query", "fill face").put("schemas", true))));
        assertEquals("model_face_fill", found.path("matches").path(0).path("name").asText());
        assertEquals("array", found.path("matches").path(0).path("inputSchema").path("properties").path("color")
                .path("type").asText());

        // Refusals are tool errors with a message for the model, not protocol errors.
        ObjectNode bad = mapper.createObjectNode();
        bad.putArray("groups").add("nope");
        McpRequestRouter.Outcome refused = call("s", "tools_enable", bad);
        assertTrue(result(refused).path("isError").asBoolean());
        assertTrue(text(refused).contains("texture.faces"));
        assertFalse(refused.toolsListChanged());
    }

    @Test
    void toolCallReachesAToolThatIsNotListed() {
        ObjectNode arguments = mapper.createObjectNode().put("part", "body");
        arguments.putArray("color").add(1).add(2).add(3).add(255);
        ObjectNode viaCatalog = mapper.createObjectNode().put("name", "model_face_fill");
        viaCatalog.set("arguments", arguments);

        McpRequestRouter.Outcome outcome = call("s", "tool_call", viaCatalog);
        assertFalse(outcome.toolsListChanged());
        // The result is the tool's own, exactly as a direct call gives it...
        assertEquals(result(call("s", "model_face_fill", arguments)), result(outcome));
        assertEquals("{\"filled\":\"body\"}", text(outcome));
        // ...the handler saw the same arguments both times...
        assertEquals(List.of(arguments, arguments), painted);
        // ...and raw-text results stay raw.
        assertEquals("# Faces", text(call("s", "tool_call", mapper.createObjectNode().put("name", "model_face_guide"))));

        // Arguments that do not fit the schema never reach the handler.
        ObjectNode wrong = mapper.createObjectNode().put("name", "model_face_fill");
        wrong.putObject("arguments").put("part", 7);
        McpRequestRouter.Outcome invalid = call("s", "tool_call", wrong);
        assertTrue(result(invalid).path("isError").asBoolean());
        assertTrue(text(invalid).contains("arguments.part: expected string, got integer"));
        assertTrue(text(invalid).contains("arguments.color is required"));
        assertTrue(text(invalid).contains("Input schema"));
        assertEquals(2, painted.size());

        // Unknown and retired names teach.
        McpRequestRouter.Outcome unknown = call("s", "tool_call", mapper.createObjectNode().put("name", "model_face_fil"));
        assertTrue(result(unknown).path("isError").asBoolean());
        assertTrue(text(unknown).contains("model_face_fill"));
        McpRequestRouter.Outcome retired = call("s", "tool_call", mapper.createObjectNode().put("name", "tex_fill_rect"));
        assertTrue(text(retired).contains("was retired"));
        assertTrue(text(retired).contains("tex_fill"));
    }

    @Test
    void anUnlistedToolStillAnswersADirectCall() {
        // A client holding an older list (or one that never re-read it) keeps working.
        assertFalse(listed("s").contains("model_face_guide"));
        assertEquals("# Faces", text(call("s", "model_face_guide", null)));
        McpRequestRouter.Outcome unknown = call("s", "no_such_tool", null);
        assertNotNull(unknown.response().error());
        assertTrue(unknown.response().error().message().contains("tool_search"));
    }

    @Test
    void aPresetOpensASessionWithGroupsEnabled() {
        McpRequestRouter.Outcome opened = router.route(new McpJsonRpc.Request("2.0", 1, "initialize", null), null, "all");
        assertTrue(listed(opened.openedSession()).contains("model_face_fill"));

        System.setProperty(McpRequestRouter.DEFAULT_PRESET_PROPERTY, "texture.faces");
        try {
            assertTrue(listed(route(null, "initialize", null).openedSession()).contains("model_face_fill"));
            assertTrue(listed("never-initialized").contains("model_face_fill"));
        } finally {
            System.clearProperty(McpRequestRouter.DEFAULT_PRESET_PROPERTY);
        }
    }

    @Test
    void withoutACatalogEveryToolIsListed() {
        McpToolRegistry registry = new McpToolRegistry();
        registry.register(new McpTool("a", "d", McpSchema.of(mapper).build(), args -> "x"));
        McpRequestRouter flat = new McpRequestRouter(registry, mapper);
        assertFalse(flat.listsOnDemand());
        McpRequestRouter.Outcome init = flat.route(new McpJsonRpc.Request("2.0", 1, "initialize", null), null, null);
        assertNull(init.openedSession());
        assertFalse(mapper.valueToTree(init.response().result()).path("capabilities").path("tools")
                .path("listChanged").asBoolean());
        JsonNode list = mapper.valueToTree(flat.handle(new McpJsonRpc.Request("2.0", 1, "tools/list", null)).result());
        assertEquals(1, list.path("tools").size());
        // Notifications never get a response.
        assertNull(flat.handle(new McpJsonRpc.Request("2.0", null, "notifications/cancelled", null)));
    }
}
