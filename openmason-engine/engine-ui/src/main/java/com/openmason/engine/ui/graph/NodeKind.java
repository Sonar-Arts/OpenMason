package com.openmason.engine.ui.graph;

import com.openmason.engine.format.omui.UiGraph.GraphNode;
import com.openmason.engine.format.omui.io.NativeAuthor;
import com.openmason.engine.format.omui.io.WireTypes;

import java.lang.reflect.Type;
import java.util.List;
import java.util.Map;

/**
 * A versioned node kind (#291) as editors see it. What it checks and compiles to is the compiler's
 * ({@code graph_kinds} in the native authoring core).
 *
 * @param version the newest {@code kindVersion} the compiler understands
 * @param isEvent an entry point that starts a chain; other nodes' roles follow from their ports
 */
public record NodeKind(String id, int version, String title, String category, String doc, List<PropSpec> props,
                       boolean isEvent) {

    private static final Type BY_NODE = WireTypes.map(NodePorts.class);

    /** The node's ports given its properties; none while they cannot be told. */
    public NodePorts ports(KindContext ctx, GraphNode node) {
        return ports(ctx, List.of(node)).get(node.id());
    }

    /** The ports of nodes of one body, by node id. */
    public static Map<String, NodePorts> ports(KindContext ctx, List<GraphNode> nodes) {
        return NativeAuthor.ask(BY_NODE, "graph_ports", ctx.env(), ctx.graph(),
            ctx.function() == null ? "" : ctx.function().id(), nodes);
    }
}
