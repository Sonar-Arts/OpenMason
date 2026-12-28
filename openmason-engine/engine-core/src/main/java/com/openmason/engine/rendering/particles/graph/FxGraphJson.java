package com.openmason.engine.rendering.particles.graph;

import com.fasterxml.jackson.databind.ObjectMapper;
import com.fasterxml.jackson.databind.node.ObjectNode;
import com.openmason.engine.rendering.particles.wire.FxWire;
import com.openmason.engine.rendering.particles.wire.ParticleApi;

import java.io.IOException;
import java.lang.foreign.MemorySegment;
import java.nio.charset.StandardCharsets;

/**
 * JSON form of the {@link FxGraph} IR ({@value #FORMAT} v{@value FxGraph#VERSION}):
 * <pre>{@code
 * { "format": "openmason.fxgraph", "version": 1,
 *   "attributes": [ { "name": "heat", "type": "float", "default": [0] } ],
 *   "stages": [ { "stage": "particle_update", "modules": [
 *       { "name": "lifetime", "builtin": "lifetime" },
 *       { "name": "swirl", "nodes": [
 *           { "id": "p", "op": "read", "attribute": "position" },
 *           { "id": "c", "op": "curl", "in": ["p"] },
 *           { "id": "k", "op": "const", "values": [0.8] }, ... ] } ] } ] }
 * }</pre>
 * Writing then reading reproduces the graph exactly (records compare equal).
 */
public final class FxGraphJson {

    public static final String FORMAT = "openmason.fxgraph";

    private static final ObjectMapper MAPPER = new ObjectMapper();

    private FxGraphJson() {
    }

    public static String write(FxGraph graph) {
        byte[] wire = FxWire.encode(graph, FxWire::put);
        return ParticleApi.text(ParticleApi.take(arena -> {
            MemorySegment w = ParticleApi.segment(arena, wire);
            return (MemorySegment) ParticleApi.GRAPH_WRITE.invokeExact(w, (long) wire.length);
        }));
    }

    public static FxGraph read(String json) throws IOException {
        byte[] text = json.getBytes(StandardCharsets.UTF_8);
        return FxWire.graph(new FxWire.Reader(ParticleApi.read(arena -> {
            MemorySegment t = ParticleApi.segment(arena, text);
            return (MemorySegment) ParticleApi.GRAPH_READ.invokeExact(t, (long) text.length);
        })));
    }

    /** The graph as a JSON tree, for editors that change one. */
    public static ObjectNode toJson(FxGraph graph) {
        try {
            return (ObjectNode) MAPPER.readTree(write(graph));
        } catch (IOException e) {
            throw new IllegalStateException(e);
        }
    }
}
