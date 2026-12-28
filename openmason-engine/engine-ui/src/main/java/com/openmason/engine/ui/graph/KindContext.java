package com.openmason.engine.ui.graph;

import com.openmason.engine.format.omui.UiGraph;

/**
 * Where a node is, for {@link NodeKind#ports}: what the graph sees, the graph, and the body the node is in.
 *
 * @param function the function whose body holds the node, or null for the event graph
 */
public record KindContext(GraphEnvironment env, UiGraph graph, UiGraph.GraphFunction function) {
}
