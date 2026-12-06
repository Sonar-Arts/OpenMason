package com.openmason.main.systems.mcp;

import com.fasterxml.jackson.databind.ObjectMapper;
import com.sun.net.httpserver.HttpExchange;
import com.sun.net.httpserver.HttpHandler;
import com.sun.net.httpserver.HttpServer;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.InetSocketAddress;
import java.net.URLDecoder;
import java.nio.charset.StandardCharsets;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.concurrent.BlockingQueue;
import java.util.concurrent.ConcurrentHashMap;
import java.util.concurrent.CopyOnWriteArrayList;
import java.util.concurrent.Executors;
import java.util.concurrent.LinkedBlockingQueue;
import java.util.concurrent.ThreadFactory;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicInteger;

/**
 * Embedded HTTP server exposing the MCP streamable-HTTP transport.
 *
 * <p>Single endpoint at {@code /mcp}:
 * <ul>
 *   <li>{@code POST} — one JSON-RPC message; tool calls complete synchronously over the request and
 *       the answer is JSON. {@code initialize} answers with an {@code Mcp-Session-Id} header, which the
 *       client sends back on every later request (requests without one share a default session;
 *       unknown ids are accepted, so a client survives an editor restart). {@code ?tools=<groups>} on
 *       the URL presets the groups / profiles the session lists (#176).</li>
 *   <li>{@code GET} with {@code Accept: text/event-stream} — the session's server-to-client stream.
 *       It only carries {@code notifications/tools/list_changed} (a session enabled or disabled tool
 *       groups) and keep-alive comments.</li>
 *   <li>{@code DELETE} — ends the session.</li>
 * </ul>
 * A session without an open stream gets the list-changed notification on the POST that caused it,
 * answered as a short event stream (notification, then the response) when the client accepts one.
 *
 * <p>Bound to {@code 127.0.0.1} only. Not intended to be reachable off-host.
 */
public final class McpHttpServer {

    private static final Logger logger = LoggerFactory.getLogger(McpHttpServer.class);

    private static final String SESSION_HEADER = "Mcp-Session-Id";
    private static final String EVENT_STREAM = "text/event-stream";
    private static final String LIST_CHANGED = "{\"jsonrpc\":\"2.0\",\"method\":\"notifications/tools/list_changed\"}";
    /** Queue entry that ends a stream. */
    private static final String END_OF_STREAM = "";
    /** Idle streams get a comment this often, so a vanished client is noticed and its thread freed. */
    private static final long KEEPALIVE_SECONDS = 15;

    private final int port;
    private final McpRequestRouter router;
    private final ObjectMapper mapper;
    /** Open server-to-client streams by session id ("" = the default session). */
    private final Map<String, List<BlockingQueue<String>>> streams = new ConcurrentHashMap<>();

    private HttpServer server;

    public McpHttpServer(int port, McpRequestRouter router, ObjectMapper mapper) {
        this.port = port;
        this.router = router;
        this.mapper = mapper;
    }

    public void start() throws IOException {
        if (server != null) {
            throw new IllegalStateException("MCP server already started");
        }
        server = HttpServer.create(new InetSocketAddress("127.0.0.1", port), 0);
        server.createContext("/mcp", new McpHandler());
        server.setExecutor(Executors.newCachedThreadPool(new NamedThreadFactory("OpenMason-MCP")));
        server.start();
        logger.info("MCP server listening on http://127.0.0.1:{}/mcp", port());
    }

    /** The bound port (the requested one, or the one the system picked for port 0). */
    public int port() {
        return server != null ? server.getAddress().getPort() : port;
    }

    public void stop() {
        if (server != null) {
            for (List<BlockingQueue<String>> open : streams.values()) {
                for (BlockingQueue<String> queue : open) {
                    queue.offer(END_OF_STREAM);
                }
            }
            server.stop(1);
            server = null;
            logger.info("MCP server stopped");
        }
    }

    /** Queues a message on every open stream of a session; false when it has none. */
    private boolean push(String session, String json) {
        List<BlockingQueue<String>> open = streams.get(session);
        if (open == null || open.isEmpty()) {
            return false;
        }
        boolean delivered = false;
        for (BlockingQueue<String> queue : open) {
            delivered |= queue.offer(json);
        }
        return delivered;
    }

    private final class McpHandler implements HttpHandler {

        @Override
        public void handle(HttpExchange exchange) throws IOException {
            try {
                String method = exchange.getRequestMethod();
                String header = exchange.getRequestHeaders().getFirst(SESSION_HEADER);
                String session = header == null || header.isBlank() ? null : header.trim();
                if ("OPTIONS".equalsIgnoreCase(method)) {
                    sendNoContent(exchange);
                    return;
                }
                if ("GET".equalsIgnoreCase(method)) {
                    if (!router.listsOnDemand() || !accepts(exchange, EVENT_STREAM)) {
                        sendStatus(exchange, 405, "Method Not Allowed");
                        return;
                    }
                    serveStream(exchange, session == null ? "" : session);
                    return;
                }
                if ("DELETE".equalsIgnoreCase(method)) {
                    if (session != null) {
                        router.closeSession(session);
                        push(session, END_OF_STREAM);
                    }
                    sendStatus(exchange, 200, "OK");
                    return;
                }
                if (!"POST".equalsIgnoreCase(method)) {
                    sendStatus(exchange, 405, "Method Not Allowed");
                    return;
                }

                byte[] requestBody;
                try (InputStream in = exchange.getRequestBody()) {
                    requestBody = in.readAllBytes();
                }

                McpJsonRpc.Request request;
                try {
                    request = mapper.readValue(requestBody, McpJsonRpc.Request.class);
                } catch (Exception e) {
                    McpJsonRpc.Response parseFail = McpJsonRpc.Response.fail(
                            null, McpJsonRpc.PARSE_ERROR, "Parse error: " + e.getMessage());
                    sendJson(exchange, 200, parseFail);
                    return;
                }

                McpRequestRouter.Outcome outcome = router.route(request, session, queryValue(exchange, "tools"));
                if (outcome.openedSession() != null) {
                    exchange.getResponseHeaders().set(SESSION_HEADER, outcome.openedSession());
                }
                McpJsonRpc.Response response = outcome.response();
                if (response == null) {
                    // Notification — no body, 202 per MCP spec.
                    sendStatus(exchange, 202, "Accepted");
                    return;
                }
                if (outcome.toolsListChanged() && !push(session == null ? "" : session, LIST_CHANGED)
                        && accepts(exchange, EVENT_STREAM)) {
                    // No stream to push on: the notification rides the response.
                    sendEvents(exchange, LIST_CHANGED, mapper.writeValueAsString(response));
                    return;
                }
                sendJson(exchange, 200, response);
            } catch (Exception e) {
                logger.error("Unhandled MCP request error", e);
                try {
                    sendStatus(exchange, 500, "Internal Server Error");
                } catch (IOException ignored) {
                }
            } finally {
                exchange.close();
            }
        }

        /** Holds the exchange open as the session's event stream until the client or the server ends it. */
        private void serveStream(HttpExchange exchange, String session) throws IOException {
            BlockingQueue<String> queue = new LinkedBlockingQueue<>();
            List<BlockingQueue<String>> open = streams.computeIfAbsent(session, k -> new CopyOnWriteArrayList<>());
            open.add(queue);
            try {
                exchange.getResponseHeaders().set("Content-Type", EVENT_STREAM);
                exchange.getResponseHeaders().set("Cache-Control", "no-cache");
                applyCors(exchange);
                exchange.sendResponseHeaders(200, 0);
                OutputStream out = exchange.getResponseBody();
                out.write(": open\n\n".getBytes(StandardCharsets.UTF_8));
                out.flush();
                while (true) {
                    String message = queue.poll(KEEPALIVE_SECONDS, TimeUnit.SECONDS);
                    if (END_OF_STREAM.equals(message)) {
                        break;
                    }
                    out.write((message == null ? ": keepalive\n\n" : event(message)).getBytes(StandardCharsets.UTF_8));
                    out.flush();
                }
            } catch (IOException e) {
                // The client went away.
            } catch (InterruptedException e) {
                Thread.currentThread().interrupt();
            } finally {
                open.remove(queue);
            }
        }

        private void sendEvents(HttpExchange exchange, String... messages) throws IOException {
            StringBuilder body = new StringBuilder();
            for (String message : messages) {
                body.append(event(message));
            }
            byte[] bytes = body.toString().getBytes(StandardCharsets.UTF_8);
            exchange.getResponseHeaders().set("Content-Type", EVENT_STREAM);
            exchange.getResponseHeaders().set("Cache-Control", "no-cache");
            applyCors(exchange);
            exchange.sendResponseHeaders(200, bytes.length);
            try (OutputStream out = exchange.getResponseBody()) {
                out.write(bytes);
            }
        }

        private static String event(String json) {
            return "event: message\ndata: " + json + "\n\n";
        }

        private static boolean accepts(HttpExchange exchange, String type) {
            List<String> accept = exchange.getRequestHeaders().get("Accept");
            if (accept == null) {
                return false;
            }
            for (String value : accept) {
                if (value.toLowerCase(Locale.ROOT).contains(type)) {
                    return true;
                }
            }
            return false;
        }

        /** A query parameter of the request URL, URL-decoded; null when absent. */
        private static String queryValue(HttpExchange exchange, String name) {
            String query = exchange.getRequestURI().getRawQuery();
            if (query == null) {
                return null;
            }
            for (String pair : query.split("&")) {
                int eq = pair.indexOf('=');
                if (eq > 0 && pair.substring(0, eq).equals(name)) {
                    return URLDecoder.decode(pair.substring(eq + 1), StandardCharsets.UTF_8);
                }
            }
            return null;
        }

        private void sendJson(HttpExchange exchange, int code, Object body) throws IOException {
            byte[] bytes = mapper.writeValueAsBytes(body);
            exchange.getResponseHeaders().set("Content-Type", "application/json");
            applyCors(exchange);
            exchange.sendResponseHeaders(code, bytes.length);
            try (OutputStream out = exchange.getResponseBody()) {
                out.write(bytes);
            }
        }

        private void sendStatus(HttpExchange exchange, int code, String text) throws IOException {
            byte[] bytes = text.getBytes(StandardCharsets.UTF_8);
            exchange.getResponseHeaders().set("Content-Type", "text/plain; charset=utf-8");
            applyCors(exchange);
            exchange.sendResponseHeaders(code, bytes.length);
            try (OutputStream out = exchange.getResponseBody()) {
                out.write(bytes);
            }
        }

        private void sendNoContent(HttpExchange exchange) throws IOException {
            applyCors(exchange);
            exchange.sendResponseHeaders(204, -1);
        }

        private void applyCors(HttpExchange exchange) {
            exchange.getResponseHeaders().set("Access-Control-Allow-Origin", "*");
            exchange.getResponseHeaders().set("Access-Control-Allow-Methods", "GET, POST, DELETE, OPTIONS");
            exchange.getResponseHeaders().set("Access-Control-Allow-Headers",
                    "Content-Type, Accept, Mcp-Session-Id, Mcp-Protocol-Version, Last-Event-ID");
            exchange.getResponseHeaders().set("Access-Control-Expose-Headers", SESSION_HEADER);
        }
    }

    private static final class NamedThreadFactory implements ThreadFactory {
        private final String prefix;
        private final AtomicInteger counter = new AtomicInteger();

        NamedThreadFactory(String prefix) {
            this.prefix = prefix;
        }

        @Override
        public Thread newThread(Runnable r) {
            Thread t = new Thread(r, prefix + "-" + counter.incrementAndGet());
            t.setDaemon(true);
            return t;
        }
    }
}
