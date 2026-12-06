package com.openmason.main.systems.mcp;

import java.util.ArrayList;
import java.util.Collection;
import java.util.Collections;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

/**
 * Registry of MCP tools, keyed by tool name. Insertion-ordered for stable listings.
 *
 * <p>Tools belong to the group that was begun last ({@link #beginGroup}; the registry factory begins
 * one per tool contribution, #176), which is what the tool catalog lists and enables as a unit.
 * Tools registered before any group land in {@link #UNGROUPED}.
 */
public final class McpToolRegistry {

    /** Group of tools registered outside a contribution (hand-built registries in tests). */
    public static final String UNGROUPED = "other";

    /** A tool group: a plugin contribution's id, its one-line purpose and its tools in order. */
    public record Group(String id, String summary, List<McpTool> tools) {
    }

    private final Map<String, McpTool> tools = new LinkedHashMap<>();
    private final Map<String, Group> groups = new LinkedHashMap<>();
    private Group current;

    /** Tools registered from now on belong to group {@code id} (re-entering a group continues it). */
    public void beginGroup(String id, String summary) {
        current = groups.computeIfAbsent(id, k -> new Group(k, summary == null ? "" : summary, new ArrayList<>()));
    }

    public void register(McpTool tool) {
        if (tools.putIfAbsent(tool.name(), tool) != null) {
            throw new IllegalStateException("Duplicate MCP tool name: " + tool.name());
        }
        if (current == null) {
            beginGroup(UNGROUPED, "");
        }
        current.tools().add(tool);
    }

    public Collection<McpTool> all() {
        return tools.values();
    }

    public McpTool get(String name) {
        return tools.get(name);
    }

    /** The groups in registration order, each with its tools in registration order. */
    public List<Group> groups() {
        List<Group> out = new ArrayList<>(groups.size());
        for (Group g : groups.values()) {
            out.add(new Group(g.id(), g.summary(), Collections.unmodifiableList(g.tools())));
        }
        return out;
    }
}
