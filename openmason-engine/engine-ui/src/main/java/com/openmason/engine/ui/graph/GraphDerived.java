package com.openmason.engine.ui.graph;

import com.openmason.engine.format.omui.OmuiArchive;
import com.openmason.engine.format.omui.UiFormatException;
import com.openmason.engine.format.omui.io.NativeAuthor;
import com.openmason.engine.format.omui.io.WireTypes;
import com.openmason.engine.format.sbui.SbuiExporter;
import com.openmason.engine.ui.runtime.UiDocumentSource;

import java.lang.reflect.Type;
import java.util.List;

/**
 * Graph Lua as SBUI derived caches (#291): {@code derived/graphs/<id>.lua}, keyed to the
 * graph's canonical source hash and {@link GraphCompiler#VERSION}. The runtime uses a
 * cache only while both keys still match and compiles the graph itself otherwise, so a cache
 * is never edited and never the only copy of anything.
 */
public final class GraphDerived {

    private static final Type INPUTS = WireTypes.list(SbuiExporter.DerivedInput.class);

    private GraphDerived() {
    }

    /** {@code graphs/<id>.lua} (under {@code derived/}). */
    public static String name(String graphId) {
        return "graphs/" + graphId + ".lua";
    }

    /**
     * Release Lua of every graph of {@code doc}, ready for {@link SbuiExporter.Options#derived()}.
     *
     * @param source components and shared scripts the graphs reference (signals, Lua signatures)
     * @throws UiFormatException listing every graph error with its node ({@code GRAPH_INVALID})
     */
    public static List<SbuiExporter.DerivedInput> compileAll(OmuiArchive doc, UiDocumentSource source)
            throws UiFormatException {
        GraphEnvironment env = DocumentEnvironment.of(doc, source);
        return NativeAuthor.call(INPUTS, "graph_derived", new GraphEnvironment(doc, env.components(), env.scripts()));
    }
}
