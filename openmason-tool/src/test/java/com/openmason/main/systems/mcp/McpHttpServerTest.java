package com.openmason.main.systems.mcp;

import com.fasterxml.jackson.annotation.JsonInclude;
import com.fasterxml.jackson.databind.JsonNode;
import com.fasterxml.jackson.databind.ObjectMapper;
import com.openmason.engine.toolcatalog.ToolCatalog;
import org.junit.jupiter.api.AfterEach;
import org.junit.jupiter.api.BeforeEach;
import org.junit.jupiter.api.Test;
import org.junit.jupiter.api.Timeout;

import java.io.BufferedReader;
import java.io.InputStream;
import java.io.InputStreamReader;
import java.net.URI;
import java.net.http.HttpClient;
import java.net.http.HttpRequest;
import java.net.http.HttpResponse;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;
import java.util.concurrent.TimeUnit;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertFalse;
import static org.junit.jupiter.api.Assertions.assertNotNull;
import static org.junit.jupiter.api.Assertions.assertNull;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/**
 * The MCP HTTP transport end to end over loopback (#176): the session id header, the server-to-client
 * event stream carrying {@code notifications/tools/list_changed}, the notification riding the POST
 * when no stream is open, presets on the URL, and session end.
 */
@Timeout(value = 60, unit = TimeUnit.SECONDS)
class McpHttpServerTest {

    private static final String LIST_CHANGED = "{\"jsonrpc\":\"2.0\",\"method\":\"notifications/tools/list_changed\"}";
    private static final String ENABLE =
            "{\"jsonrpc\":\"2.0\",\"id\":7,\"method\":\"tools/call\",\"params\":{\"name\":\"tools_enable\","
                    + "\"arguments\":{\"groups\":[\"extra\"]}}}";

    private final ObjectMapper mapper = new ObjectMapper()
            .setSerializationInclusion(JsonInclude.Include.NON_NULL);
    private final HttpClient client = HttpClient.newHttpClient();
    private McpToolCatalog catalog;
    private McpHttpServer server;
    private URI endpoint;

    @BeforeEach
    void setUp() throws Exception {
        assumeTrue(ToolCatalog.isAvailable(), "native tool catalog unavailable");
        McpToolRegistry registry = new McpToolRegistry();
        registry.beginGroup("core.meta", "Orientation");
        registry.register(new McpTool("model_summary", "Digest.", McpSchema.of(mapper).build(), args -> "ok"));
        registry.beginGroup("extra", "Extra tools");
        registry.register(new McpTool("extra_tool", "An extra tool.", McpSchema.of(mapper).build(), args -> "extra"));
        catalog = McpToolCatalog.build(registry, mapper);
        server = new McpHttpServer(0, new McpRequestRouter(registry, mapper, catalog), mapper);
        server.start();
        endpoint = URI.create("http://127.0.0.1:" + server.port() + "/mcp");
    }

    @AfterEach
    void tearDown() {
        if (server != null) {
            server.stop();
        }
        if (catalog != null) {
            catalog.close();
        }
    }

    private HttpResponse<String> post(URI uri, String session, String accept, String body) throws Exception {
        HttpRequest.Builder request = HttpRequest.newBuilder(uri)
                .header("Content-Type", "application/json")
                .header("Accept", accept)
                .POST(HttpRequest.BodyPublishers.ofString(body));
        if (session != null) {
            request.header("Mcp-Session-Id", session);
        }
        return client.send(request.build(), HttpResponse.BodyHandlers.ofString());
    }

    private String initialize(URI uri) throws Exception {
        HttpResponse<String> response = post(uri, null, "application/json, text/event-stream",
                "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":{\"protocolVersion\":\"2025-03-26\"}}");
        assertEquals(200, response.statusCode());
        String session = response.headers().firstValue("Mcp-Session-Id").orElse(null);
        assertNotNull(session, "initialize must assign a session id");
        return session;
    }

    private List<String> listed(String session) throws Exception {
        HttpResponse<String> response = post(endpoint, session, "application/json",
                "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/list\"}");
        assertEquals("application/json", response.headers().firstValue("Content-Type").orElse(""));
        List<String> names = new ArrayList<>();
        mapper.readTree(response.body()).path("result").path("tools").forEach(t -> names.add(t.path("name").asText()));
        return names;
    }

    /** The JSON payloads of the events in an SSE body. */
    private static List<String> events(String body) {
        List<String> out = new ArrayList<>();
        for (String line : body.split("\n")) {
            if (line.startsWith("data: ")) {
                out.add(line.substring(6));
            }
        }
        return out;
    }

    @Test
    void theStreamCarriesListChangedForItsSessionOnly() throws Exception {
        String a = initialize(endpoint);
        String b = initialize(endpoint);
        assertFalse(listed(a).contains("extra_tool"));

        try (Stream streamA = open(a); Stream streamB = open(b)) {
            // With a stream open, the POST answers plain JSON and the notification goes down the stream.
            HttpResponse<String> response = post(endpoint, a, "application/json, text/event-stream", ENABLE);
            assertEquals("application/json", response.headers().firstValue("Content-Type").orElse(""));
            JsonNode result = mapper.readTree(response.body()).path("result");
            assertFalse(result.path("isError").asBoolean());
            assertEquals(LIST_CHANGED, streamA.nextData());
            assertTrue(listed(a).contains("extra_tool"));
            assertFalse(listed(b).contains("extra_tool"));

            // Session b's stream saw nothing: its own change is the first thing it gets.
            post(endpoint, b, "application/json", ENABLE);
            assertEquals(LIST_CHANGED, streamB.nextData());

            // Enabling again changes nothing: no second notification before the disable's.
            post(endpoint, a, "application/json", ENABLE);
            post(endpoint, a, "application/json", ENABLE.replace("tools_enable", "tools_disable"));
            assertEquals(LIST_CHANGED, streamA.nextData());
            assertFalse(listed(a).contains("extra_tool"));
        }
    }

    @Test
    void withoutAStreamTheNotificationRidesThePost() throws Exception {
        String session = initialize(endpoint);
        HttpResponse<String> response = post(endpoint, session, "application/json, text/event-stream", ENABLE);
        assertEquals("text/event-stream", response.headers().firstValue("Content-Type").orElse(""));
        List<String> events = events(response.body());
        assertEquals(2, events.size());
        assertEquals(LIST_CHANGED, events.get(0));
        JsonNode answer = mapper.readTree(events.get(1));
        assertEquals(7, answer.path("id").asInt());
        assertTrue(answer.path("result").path("content").path(0).path("text").asText().contains("\"added\":[\"extra\"]"));

        // A call that changes nothing, and a client that does not accept a stream, get plain JSON.
        assertEquals("application/json", post(endpoint, session, "application/json, text/event-stream", ENABLE)
                .headers().firstValue("Content-Type").orElse(""));
        String other = initialize(endpoint);
        assertEquals("application/json", post(endpoint, other, "application/json", ENABLE)
                .headers().firstValue("Content-Type").orElse(""));
        assertTrue(listed(other).contains("extra_tool"));
    }

    @Test
    void presetsSessionEndAndSessionlessClients() throws Exception {
        // ?tools= presets what the session lists.
        String preset = initialize(URI.create(endpoint + "?tools=extra"));
        assertTrue(listed(preset).contains("extra_tool"));
        assertTrue(listed(initialize(URI.create(endpoint + "?tools=all"))).contains("extra_tool"));

        // DELETE ends the session: its state is gone (the id still answers, with the core set).
        HttpResponse<String> deleted = client.send(HttpRequest.newBuilder(endpoint).header("Mcp-Session-Id", preset)
                .DELETE().build(), HttpResponse.BodyHandlers.ofString());
        assertEquals(200, deleted.statusCode());
        assertFalse(listed(preset).contains("extra_tool"));

        // No session header: the shared default session; tools answer either way.
        assertEquals(List.of("tool_catalog", "tool_search", "tools_enable", "tools_disable", "tool_call",
                "model_summary"), listed(null));
        HttpResponse<String> direct = post(endpoint, null, "application/json",
                "{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"tools/call\",\"params\":{\"name\":\"extra_tool\"}}");
        assertEquals("extra", mapper.readTree(direct.body()).path("result").path("content").path(0).path("text").asText());
        assertNull(direct.headers().firstValue("Mcp-Session-Id").orElse(null));

        // Notifications are accepted without a body; a GET that is not an event stream is refused.
        assertEquals(202, post(endpoint, preset, "application/json",
                "{\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\"}").statusCode());
        assertEquals(405, client.send(HttpRequest.newBuilder(endpoint).GET().build(),
                HttpResponse.BodyHandlers.ofString()).statusCode());
    }

    @Test
    void stoppingTheServerEndsOpenStreams() throws Exception {
        String session = initialize(endpoint);
        try (Stream stream = open(session)) {
            server.stop();
            server = null;
            assertNull(stream.nextData(), "the stream ends when the server stops");
        }
    }

    private Stream open(String session) throws Exception {
        HttpResponse<InputStream> response = client.send(HttpRequest.newBuilder(endpoint)
                .header("Accept", "text/event-stream").header("Mcp-Session-Id", session).GET().build(),
                HttpResponse.BodyHandlers.ofInputStream());
        assertEquals(200, response.statusCode());
        assertEquals("text/event-stream", response.headers().firstValue("Content-Type").orElse(""));
        Stream stream = new Stream(new BufferedReader(new InputStreamReader(response.body(), StandardCharsets.UTF_8)));
        // The server registers the stream before it writes the opening comment.
        assertEquals(": open", stream.reader.readLine());
        return stream;
    }

    private record Stream(BufferedReader reader) implements AutoCloseable {

        /** The next event's JSON (comments skipped), or null at the end of the stream. */
        String nextData() throws Exception {
            String line;
            while ((line = reader.readLine()) != null) {
                if (line.startsWith("data: ")) {
                    return line.substring(6);
                }
            }
            return null;
        }

        @Override
        public void close() throws Exception {
            reader.close();
        }
    }
}
