package com.openmason.engine.ui.graph;

import com.openmason.engine.format.omui.UiGraph;
import com.openmason.engine.format.omui.io.NativeAuthor;
import com.openmason.engine.format.omui.io.WireTypes;

import java.lang.reflect.Type;
import java.util.List;

/**
 * Compiles behavior graphs to readable, source-mapped Lua for the #292 runtime (#291), in the native authoring core
 * ({@code graph.hpp}). There is no graph interpreter: a graph is a visual layer over Lua, sharing its sandbox,
 * scheduler and budgets.
 *
 * <p>The chunk is called with {@code (ui, script, dbg, dbgv)} in the environment of the
 * document's script context and returns its hooks ({@code on_open}, {@code update},
 * {@code on_close}). Output is deterministic: the same graph, environment and
 * {@link #VERSION} always give the same bytes, which is what the SBUI {@code derived/} cache is
 * keyed to.
 */
public final class GraphCompiler {

    private record Identity(String id, String version) {
    }

    private static final Identity IDENTITY = NativeAuthor.ask(Identity.class, "graph_compiler");
    private static final Type DIAGNOSTICS = WireTypes.list(GraphDiagnostic.class);

    /** Compiler id recorded with derived caches. */
    public static final String COMPILER = IDENTITY.id();
    /** Another one whenever generated code changes for the same graph; stale caches then regenerate. */
    public static final String VERSION = IDENTITY.version();

    private GraphCompiler() {
    }

    /** Checks only: every diagnostic, no code. */
    public static List<GraphDiagnostic> validate(UiGraph graph, GraphEnvironment env) {
        return NativeAuthor.ask(DIAGNOSTICS, "graph_validate", env, graph);
    }

    /**
     * @param debug true adds the trace calls the preview's active-node highlighting, watches
     *              and breakpoints use; release code (game, derived caches) has none
     */
    public static CompiledGraph compile(UiGraph graph, GraphEnvironment env, boolean debug) {
        return NativeAuthor.ask(CompiledGraph.class, "graph_compile", env, graph, debug);
    }

    /** SHA-256 of the graph's canonical {@code graphs/<id>.graph.json} bytes. */
    public static String sourceSha256(UiGraph graph) {
        return NativeAuthor.ask(String.class, "graph_source_sha256", graph);
    }
}
