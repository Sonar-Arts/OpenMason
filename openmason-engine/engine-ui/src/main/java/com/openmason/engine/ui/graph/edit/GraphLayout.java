package com.openmason.engine.ui.graph.edit;

import java.util.List;

/**
 * Editor-only annotations of a graph (#291): comment frames and node groups, stored apart from
 * the graph's semantics in {@code editor/graphs/<id>.layout.json}. Runtimes ignore {@code editor/}
 * entries, and the graph file's source hash (the derived-cache key) never sees them, so
 * annotating a graph never invalidates its compiled Lua. Node positions stay on the nodes
 * ({@code x}, {@code y}), where the format put them; the compiler ignores them too.
 */
public record GraphLayout(List<Comment> comments, List<Group> groups) {

    static final GraphLayout EMPTY = new GraphLayout(List.of(), List.of());

    /**
     * A resizable comment frame on one body's canvas.
     *
     * @param function {@code ""} for the event graph, else the function id
     * @param color    {@code #RRGGBB(AA)} or empty for the default
     */
    public record Comment(String id, String function, double x, double y, double width, double height, String text,
                          String color) {
        public boolean contains(double px, double py) {
            return px >= x && py >= y && px <= x + width && py <= y + height;
        }
    }

    /** Nodes that select and move together, with a title. */
    public record Group(String id, String function, String title, List<String> nodes, String color) {
    }

    /** The editor entry holding a graph's layout. */
    public static String entry(String graphId) {
        return "editor/graphs/" + graphId + ".layout.json";
    }
}
