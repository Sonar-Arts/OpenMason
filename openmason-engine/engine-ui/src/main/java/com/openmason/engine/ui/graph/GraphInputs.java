package com.openmason.engine.ui.graph;

import com.openmason.engine.format.omui.UiGraph;
import com.openmason.engine.format.omui.io.NativeAuthor;

/**
 * What a graph's generated Lua depends on besides the graph itself (#291): the signatures of
 * the Lua functions it calls and the contracts of the signals it handles or emits. Their
 * SHA-256 is in the chunk's header, so a derived cache built against other signatures is
 * recognised as stale and compiled again, even when the graph file and the compiler version did not change.
 */
public final class GraphInputs {

    private GraphInputs() {
    }

    /** SHA-256 over the resolved Lua signatures and signal contracts the graph's nodes use. */
    public static String sha256(UiGraph graph, GraphEnvironment env) {
        return NativeAuthor.ask(String.class, "graph_inputs_sha256", env, graph);
    }

    /** The inputs hash recorded in a generated chunk, or null for a chunk without one. */
    public static String recorded(String lua) {
        return NativeAuthor.ask(String.class, "graph_recorded_inputs", lua);
    }
}
