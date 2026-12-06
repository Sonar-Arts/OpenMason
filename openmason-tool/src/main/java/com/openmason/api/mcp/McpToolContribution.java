package com.openmason.api.mcp;

import java.util.Objects;

/**
 * A group of MCP tools a plugin adds to the editor's MCP server (and the in-tool assistant, which
 * shares the registry). Contributors run each time the tool registry is built, in contribution
 * order, so {@code tools/list} lists a plugin's tools after the tools of the plugins it requires.
 *
 * <p>The server lists only a small core set up front (#176); a plugin's group is found through the
 * tool catalog ({@code tool_catalog} / {@code tool_search}) and listed once a session enables it,
 * so give it a {@code summary} that says when to reach for it.
 *
 * @param id          unique id of the group (also names its tool-surface snapshot in tests)
 * @param summary     one line on what the group is for, shown by {@code tool_catalog}; empty = the
 *                    catalog shows the group's first tool names instead
 * @param contributor registers the tools
 */
public record McpToolContribution(String id, String summary, McpToolContributor contributor) {

    public McpToolContribution {
        Objects.requireNonNull(id, "id");
        Objects.requireNonNull(contributor, "contributor");
        summary = summary == null ? "" : summary;
    }

    /** A group without a summary. */
    public McpToolContribution(String id, McpToolContributor contributor) {
        this(id, "", contributor);
    }
}
