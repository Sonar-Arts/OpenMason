package com.openmason.main.systems.mcp;

import com.fasterxml.jackson.annotation.JsonInclude;
import com.fasterxml.jackson.databind.JsonNode;
import com.fasterxml.jackson.databind.ObjectMapper;
import com.openmason.api.mcp.McpToolContribution;
import com.openmason.engine.toolcatalog.ToolCatalog;
import org.junit.jupiter.api.Tag;
import org.junit.jupiter.api.Test;

import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.Properties;
import java.util.Set;
import java.util.TreeSet;
import java.util.stream.Collectors;
import java.util.stream.Stream;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertFalse;
import static org.junit.jupiter.api.Assertions.assertNotNull;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/**
 * Pins the MCP tool surface: any tool add/remove/rename must show up as an
 * explicit diff against the golden list of the tool group (plugin contribution,
 * #379) it belongs to, {@code /mcp/tools/<contribution id>.txt}; each group must
 * stay under its own byte budget; and what a fresh session lists (#176: the
 * catalog tools + the core groups, everything else is loaded on demand) is
 * pinned by name and by a tight budget, because every session pays for it.
 * Regenerate the lists with {@code -Dmcp.snapshot.write=true}.
 *
 * <p>Registration is exercised exactly as {@link McpServerBootstrap} does it,
 * but with no editor services — service constructors only store the reference;
 * no tool handler is invoked here.
 */
@Tag("regression")
class McpToolsListSnapshotTest {

    /**
     * Byte budgets, one per tool group (#176): {@code group=bytes} lines of {@link #BUDGETS}. A group's
     * cost is its serialized tools/list entries (name + description + inputSchema), which is what a
     * session pays for enabling it. They replace the single whole-surface budget (60k in 2026-08,
     * raised step by step to 111k by 2026-12-06 as the surface grew to 210 tools): a client no longer
     * loads the whole surface, so growth is judged where it happens. Regenerate after a conscious
     * change with {@code -Dmcp.budgets.write=true} (measured size + 3%, rounded up to 100).
     */
    private static final Path BUDGETS = Path.of("src/test/resources/mcp/tool-budgets.properties");

    /** What a fresh session lists (#176): the catalog tools + the core groups. */
    private static final int DEFAULT_TOOLS_MAX = 15;
    private static final int DEFAULT_BYTES_BUDGET = 8_000;

    /** The tool names a fresh session lists, in order. */
    private static final Path DEFAULT_GOLDEN = Path.of("src/test/resources/mcp/default-tools.txt");

    private static McpToolRegistry buildRealRegistry() {
        ObjectMapper mapper = new ObjectMapper();
        mapper.setSerializationInclusion(JsonInclude.Include.NON_NULL);
        // Same construction path as production (McpServerBootstrap + the
        // assistant harness); no editor services — constructors only
        // store the reference. Capabilities.none() keeps the surface
        // deterministic on machines without optional integrations.
        return McpToolRegistryFactory.build(null, mapper, ToolCapabilities.none());
    }

    /** Where the per-group golden lists live in the source tree (surefire runs in the module dir). */
    private static final Path GOLDEN_DIR = Path.of("src/test/resources/mcp/tools");

    @Test
    void eachToolGroupMatchesItsGoldenList() throws IOException {
        boolean write = Boolean.getBoolean("mcp.snapshot.write");
        for (McpToolContribution group : BuiltinMcpTools.all()) {
            List<String> actual = namesOf(group);
            if (write) {
                Files.createDirectories(GOLDEN_DIR);
                Files.writeString(GOLDEN_DIR.resolve(group.id() + ".txt"), String.join("\n", actual) + "\n");
                continue;
            }
            assertEquals(readGolden(group.id()), actual, "MCP tool surface of group '" + group.id()
                    + "' changed. If intentional, regenerate with -Dmcp.snapshot.write=true");
        }
    }

    @Test
    void everyGoldenListBelongsToAToolGroup() throws IOException {
        Set<String> groups = BuiltinMcpTools.all().stream().map(McpToolContribution::id)
                .collect(Collectors.toCollection(TreeSet::new));
        try (Stream<Path> files = Files.list(GOLDEN_DIR)) {
            Set<String> golden = files.map(f -> f.getFileName().toString())
                    .filter(n -> n.endsWith(".txt")).map(n -> n.substring(0, n.length() - 4))
                    .collect(Collectors.toCollection(TreeSet::new));
            assertEquals(groups, golden, "golden lists without a tool group (or groups without a list) in "
                    + GOLDEN_DIR);
        }
    }

    @Test
    void theWholeSurfaceIsTheUnionOfItsGroups() {
        // Names are unique across groups (the registry refuses duplicates while building).
        List<String> whole = buildRealRegistry().all().stream().map(McpTool::name).sorted().toList();
        List<String> union = BuiltinMcpTools.all().stream().flatMap(g -> namesOf(g).stream()).sorted().toList();
        assertEquals(union, whole);
    }

    /** The sorted tool names one group registers on its own. */
    private static List<String> namesOf(McpToolContribution group) {
        ObjectMapper mapper = new ObjectMapper();
        mapper.setSerializationInclusion(JsonInclude.Include.NON_NULL);
        McpToolRegistry registry = new McpToolRegistry();
        group.contributor().contribute(McpToolRegistryFactory.context(null, mapper, ToolCapabilities.none(),
                registry, McpSurface.builtin()));
        return registry.all().stream().map(McpTool::name).sorted().toList();
    }

    @Test
    void everyToolHasDescriptionAndObjectSchema() {
        for (McpTool tool : buildRealRegistry().all()) {
            assertNotNull(tool.description(), tool.name() + " has no description");
            assertFalse(tool.description().isBlank(), tool.name() + " has a blank description");
            JsonNode schema = tool.inputSchema();
            assertNotNull(schema, tool.name() + " has no input schema");
            assertEquals("object", schema.path("type").asText(), tool.name() + " schema is not an object");
            assertTrue(schema.has("properties"), tool.name() + " schema has no properties node");
        }
    }

    @Test
    void eachToolGroupStaysWithinItsByteBudget() throws IOException {
        ObjectMapper mapper = new ObjectMapper();
        mapper.setSerializationInclusion(JsonInclude.Include.NON_NULL);
        Map<String, Integer> measured = new LinkedHashMap<>();
        for (McpToolRegistry.Group group : buildRealRegistry().groups()) {
            List<Object> entries = new ArrayList<>();
            for (McpTool tool : group.tools()) {
                entries.add(new ToolEntry(tool.name(), tool.description(), tool.inputSchema()));
            }
            measured.put(group.id(), mapper.writeValueAsBytes(entries).length);
        }
        if (Boolean.getBoolean("mcp.budgets.write")) {
            StringBuilder out = new StringBuilder("# Byte budget of each MCP tool group (McpToolsListSnapshotTest).\n");
            measured.forEach((id, bytes) -> out.append(id).append('=')
                    .append((int) Math.ceil(bytes * 1.03 / 100.0) * 100).append('\n'));
            Files.writeString(BUDGETS, out.toString());
            return;
        }
        Properties budgets = new Properties();
        try (InputStream in = Files.newInputStream(BUDGETS)) {
            budgets.load(in);
        }
        assertEquals(new TreeSet<>(measured.keySet()), new TreeSet<>(budgets.stringPropertyNames()),
                "groups and budgets differ in " + BUDGETS);
        measured.forEach((id, bytes) -> {
            int budget = Integer.parseInt(budgets.getProperty(id).trim());
            assertTrue(bytes <= budget, "tool group '" + id + "' lists in " + bytes + " bytes, over its " + budget
                    + " budget - shrink descriptions/schemas or consciously raise it in " + BUDGETS);
        });
    }

    @Test
    void aFreshSessionListsTheSmallCoreSet() throws IOException {
        assumeTrue(ToolCatalog.isAvailable(), "native tool catalog unavailable");
        ObjectMapper mapper = new ObjectMapper();
        mapper.setSerializationInclusion(JsonInclude.Include.NON_NULL);
        try (McpToolCatalog catalog = McpToolCatalog.build(buildRealRegistry(), mapper)) {
            List<String> names = new ArrayList<>();
            catalog.toolsList("fresh").path("tools").forEach(t -> names.add(t.path("name").asText()));
            if (Boolean.getBoolean("mcp.snapshot.write")) {
                Files.writeString(DEFAULT_GOLDEN, String.join("\n", names) + "\n");
            } else {
                assertEquals(Files.readAllLines(DEFAULT_GOLDEN), names, "the tools a fresh session lists changed. "
                        + "If intentional, regenerate with -Dmcp.snapshot.write=true");
            }
            assertTrue(names.size() <= DEFAULT_TOOLS_MAX, names.size() + " tools listed up front, over "
                    + DEFAULT_TOOLS_MAX);
            long bytes = catalog.catalog().defaultBytes();
            assertTrue(bytes <= DEFAULT_BYTES_BUDGET, "a fresh session's tools/list is " + bytes + " bytes, over the "
                    + DEFAULT_BYTES_BUDGET + " budget - every session pays this before any work");
            // Every group is in the catalog, the core ones flagged.
            JsonNode groups = mapper.readTree(catalog.call("fresh", "tool_catalog", null).json()).path("groups");
            Set<String> ids = new TreeSet<>();
            groups.forEach(g -> {
                ids.add(g.path("id").asText());
                assertFalse(g.path("summary").asText().isBlank(), g.path("id").asText() + " has no summary");
                assertEquals(McpToolCatalog.CORE_GROUPS.contains(g.path("id").asText())
                        || g.path("id").asText().equals("catalog"), g.path("core").asBoolean(), g.toString());
            });
            Set<String> expected = BuiltinMcpTools.all().stream().map(McpToolContribution::id)
                    .collect(Collectors.toCollection(TreeSet::new));
            expected.add("catalog");
            assertEquals(expected, ids);
            // Profiles only name groups that exist.
            for (McpToolCatalog.Profile profile : McpToolCatalog.PROFILES) {
                assertTrue(expected.containsAll(profile.groups()), profile.name() + " names an unknown group");
            }
        }
    }

    @Test
    void theCatalogListsEveryToolExactlyAsRegistered() throws IOException {
        assumeTrue(ToolCatalog.isAvailable(), "native tool catalog unavailable");
        ObjectMapper mapper = new ObjectMapper();
        mapper.setSerializationInclusion(JsonInclude.Include.NON_NULL);
        McpToolRegistry registry = buildRealRegistry();
        try (McpToolCatalog catalog = McpToolCatalog.build(registry, mapper)) {
            catalog.openSession("whole", "all");
            Map<String, JsonNode> listed = new LinkedHashMap<>();
            catalog.toolsList("whole").path("tools").forEach(t -> listed.put(t.path("name").asText(), t));
            // Names, descriptions and schemas are what the flat list used to carry; only the five catalog tools are new.
            for (McpTool tool : registry.all()) {
                JsonNode entry = listed.remove(tool.name());
                assertNotNull(entry, tool.name() + " is not listed with every group enabled");
                assertEquals(mapper.valueToTree(new ToolEntry(tool.name(), tool.description(), tool.inputSchema())),
                        entry, tool.name());
            }
            assertEquals(Set.of("tool_catalog", "tool_search", "tools_enable", "tools_disable", "tool_call"),
                    listed.keySet());
            // tool_search reaches every tool by its name, and tool_call accepts it.
            for (McpTool tool : registry.all()) {
                JsonNode found = mapper.readTree(catalog.call("fresh", "tool_search",
                        mapper.createObjectNode().put("query", tool.name()).put("limit", 1)).json());
                assertEquals(tool.name(), found.path("matches").path(0).path("name").asText());
            }
        }
    }

    private record ToolEntry(String name, String description, JsonNode inputSchema) {
    }

    private static List<String> readGolden(String group) throws IOException {
        try (InputStream in = McpToolsListSnapshotTest.class.getResourceAsStream("/mcp/tools/" + group + ".txt")) {
            assertNotNull(in, "missing test resource /mcp/tools/" + group + ".txt");
            return new String(in.readAllBytes(), StandardCharsets.UTF_8).lines()
                    .map(String::trim)
                    .filter(s -> !s.isEmpty())
                    .sorted()
                    .toList();
        }
    }
}
