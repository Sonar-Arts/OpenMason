package com.openmason.engine.ui.script;

import com.openmason.engine.format.omui.UiValue;
import com.openmason.engine.ui.runtime.UiDocumentInstance;
import com.openmason.engine.ui.runtime.Wire;

import java.util.LinkedHashMap;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;

/** Breakpoints, hits and values of a document's running graphs, compiled for debugging. */
public record GraphDebugger(UiDocumentInstance ui) {

    /** {@code time}: of the last one. */
    public record Hit(String graph, String node, double time, long count) {
    }

    /** A task waiting at a breakpoint. */
    public record Paused(long token, String graph, String node, String context) {
    }

    private static String key(String graph, String node) {
        return graph + "#" + node;
    }

    private UiValue get(String field) {
        return Wire.get(ui.call("graph_debug"), field);
    }

    /** Only pauses where a graph may wait. */
    public void setBreakpoint(String graph, String node, boolean on) {
        ui.call("breakpoint", UiValue.of(key(graph, node)), UiValue.of(on));
    }

    public boolean hasBreakpoint(String graph, String node) {
        return breakpoints().contains(key(graph, node));
    }

    /** As {@code graph#node}. */
    public Set<String> breakpoints() {
        return new LinkedHashSet<>(Wire.list(get("breakpoints"), Wire::text));
    }

    public Map<String, Hit> hits() {
        Map<String, Hit> out = new LinkedHashMap<>();
        Wire.fields(get("hits")).forEach((k, v) -> out.put(k, new Hit(k.substring(0, k.indexOf('#')),
            k.substring(k.indexOf('#') + 1), Wire.number(Wire.item(v, 0)), (long) Wire.number(Wire.item(v, 1)))));
        return out;
    }

    /** Null when the node never ran. */
    public Hit hit(String graph, String node) {
        return hits().get(key(graph, node));
    }

    /** The last value of an output; null before the first. */
    public UiValue value(String graph, String node, String port) {
        return Wire.fields(get("values")).get(key(graph, node) + "." + port);
    }

    /** Recent hits as {@code graph#node}, oldest first. */
    public List<String> trace() {
        return Wire.list(get("trace"), Wire::text);
    }

    public List<Paused> paused() {
        return Wire.list(get("paused"), p -> new Paused((long) Wire.number(Wire.item(p, 0)), Wire.text(Wire.item(p, 1)),
            Wire.text(Wire.item(p, 2)), Wire.text(Wire.item(p, 3))));
    }

    /** Goes on in the next frame. False when nothing waits there. */
    public boolean resume(long token) {
        return Wire.flag(ui.call("graph_resume", UiValue.of(token)));
    }

    public void resumeAll() {
        ui.call("graph_resume_all");
    }

    public void clearHistory() {
        ui.call("graph_clear");
    }
}
