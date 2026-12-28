package com.openmason.engine.ui.graph;

import com.openmason.engine.format.omui.io.NativeAuthor;
import com.openmason.engine.format.omui.io.WireList;

import java.util.List;

/**
 * Generated line → originating graph node (#291), read from the {@code -- @node} markers in the
 * Lua itself, so a cached {@code derived/} chunk maps exactly like a fresh one.
 */
public record SourceMap(String graph, List<Line> lines) {

    /** Whose a line is; {@code node} is empty for scaffolding. A marker is the comment that says so. */
    @WireList
    public record Line(String function, String node, String kind, boolean marker) {
    }

    /** A node location: {@code function} is "" for the event graph. */
    public record Location(String graph, String function, String node, String kind) {
        /** {@code count} or {@code fn:log_click/print}: the marker spelling. */
        public String key() {
            return function.isEmpty() ? node : "fn:" + function + "/" + node;
        }

        @Override
        public String toString() {
            return graph + "#" + key();
        }
    }

    public static SourceMap parse(String graph, String lua) {
        return NativeAuthor.ask(SourceMap.class, "graph_source_map", graph, lua);
    }

    /** The node owning 1-based {@code line}, or null for scaffolding lines and out-of-range lines. */
    public Location at(int line) {
        Line l = line >= 1 && line <= lines.size() ? lines.get(line - 1) : null;
        return l == null || l.node().isEmpty() ? null : new Location(graph, l.function(), l.node(), l.kind());
    }

    /** First line of a node's code (the line after its first marker), or 0. */
    public int lineOf(String function, String node) {
        for (int i = 0; i < lines.size(); i++) {
            Line l = lines.get(i);
            if (!l.marker() && !node.isEmpty() && l.function().equals(function) && l.node().equals(node)) {
                return i + 1;
            }
        }
        return 0;
    }
}
