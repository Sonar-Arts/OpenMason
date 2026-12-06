package com.openmason.engine.toolcatalog;

import org.junit.jupiter.api.BeforeEach;
import org.junit.jupiter.api.Test;

import java.util.ArrayList;
import java.util.List;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertFalse;
import static org.junit.jupiter.api.Assertions.assertNull;
import static org.junit.jupiter.api.Assertions.assertThrows;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/**
 * The {@link ToolCatalog} binding over Cenda {@code ct_*} (OpenMason #176): marshalling, error mapping and lifetime.
 * The catalog's behaviour itself is covered natively (ctest {@code tool_catalog}).
 */
class ToolCatalogTest {

    private static final String NO_ARGS = "{\"type\":\"object\",\"properties\":{}}";

    @BeforeEach
    void requireNative() {
        assumeTrue(ToolCatalog.isAvailable(), "native tool catalog unavailable: " + CendaToolCatalog.unavailableReason());
    }

    private static ToolCatalog sample() {
        ToolCatalog c = ToolCatalog.create();
        c.addGroup("core.meta", "Orientation", true);
        c.addTool("core.meta", "model_summary", "Digest of the open model — «café».", NO_ARGS);
        c.addGroup("bones", null, false);
        c.addTool("bones", "bone_create", "Create a bone.",
            "{\"type\":\"object\",\"properties\":{\"name\":{\"type\":\"string\"}},\"required\":[\"name\"]}");
        c.addProfile("rigging", "Rig work", "bones");
        c.seal();
        return c;
    }

    @Test
    void aFreshSessionListsTheCatalogAndTheCoreGroups() {
        try (ToolCatalog c = sample()) {
            String list = c.toolsList("s");
            assertTrue(list.startsWith("{\"tools\":[{\"name\":\"tool_catalog\""));
            assertTrue(list.contains("model_summary"));
            // Non-ASCII text crosses the boundary intact.
            assertTrue(list.contains("Digest of the open model — «café»."));
            assertFalse(list.contains("bone_create"));
            assertEquals(list.getBytes(java.nio.charset.StandardCharsets.UTF_8).length, c.defaultBytes());
            assertEquals(6, c.defaultToolCount());
            assertEquals(7, c.toolCount());
            assertEquals(3, c.groupCount());
            assertTrue(c.groupBytes("bones") > 0);
            assertTrue(c.groupBytes(null) > c.groupBytes("bones"));
            assertTrue(c.isMeta("tool_call"));
            assertFalse(c.isMeta("bone_create"));
            assertEquals("bones", c.groupOf("bone_create"));
            assertNull(c.groupOf("nope"));
        }
    }

    @Test
    void enablingAGroupChangesOnlyThatSession() {
        try (ToolCatalog c = sample()) {
            ToolCatalog.MetaResult r = c.metaCall("a", "tools_enable", "{\"groups\":[\"rigging\"]}");
            assertTrue(r.listChanged());
            assertTrue(r.json().contains("\"added\":[\"bones\"]"));
            assertTrue(c.toolsList("a").contains("bone_create"));
            assertFalse(c.toolsList("b").contains("bone_create"));
            assertFalse(c.metaCall("a", "tools_enable", "{\"groups\":[\"bones\"]}").listChanged());
            assertTrue(c.metaCall("a", "tool_catalog", null).json().contains("\"id\":\"bones\""));

            assertTrue(c.openSession("preset", "all"));
            assertFalse(c.openSession("preset", null));
            assertTrue(c.toolsList("preset").contains("bone_create"));
            assertEquals(3, c.sessionCount());
            assertTrue(c.closeSession("preset"));
            assertFalse(c.closeSession("preset"));
        }
    }

    @Test
    void refusedCallsCarryAMessageForTheModel() {
        try (ToolCatalog c = sample()) {
            ToolCatalog.CallException unknownGroup = assertThrows(ToolCatalog.CallException.class,
                () -> c.metaCall("a", "tools_enable", "{\"groups\":[\"nope\"]}"));
            assertEquals(ToolCatalog.Kind.UNKNOWN, unknownGroup.kind());
            assertTrue(unknownGroup.getMessage().contains("rigging"));

            assertEquals("{\"name\":\"bone_create\",\"arguments\":{\"name\":\"hip\"}}",
                c.resolveCall("{\"name\":\"bone_create\",\"arguments\":{\"name\":\"hip\"}}"));
            ToolCatalog.CallException schema = assertThrows(ToolCatalog.CallException.class,
                () -> c.resolveCall("{\"name\":\"bone_create\",\"arguments\":{\"name\":3}}"));
            assertEquals(ToolCatalog.Kind.SCHEMA, schema.kind());
            assertTrue(schema.getMessage().contains("arguments.name: expected string, got integer"));
            ToolCatalog.CallException unknownTool = assertThrows(ToolCatalog.CallException.class,
                () -> c.resolveCall("{\"name\":\"bone_make\"}"));
            assertEquals(ToolCatalog.Kind.UNKNOWN, unknownTool.kind());
            assertTrue(unknownTool.getMessage().contains("bone_create"));
            assertEquals(ToolCatalog.Kind.ARGUMENTS, assertThrows(ToolCatalog.CallException.class,
                () -> c.resolveCall("not json")).kind());
        }
    }

    @Test
    void definitionErrorsAndLifetime() {
        ToolCatalog c = ToolCatalog.create();
        assertThrows(IllegalStateException.class, () -> c.toolsList(null), "not sealed");
        c.addGroup("g", "", false);
        assertThrows(IllegalArgumentException.class, () -> c.addGroup("g", "", false));
        assertThrows(IllegalArgumentException.class, () -> c.addTool("g", "t", "d", "[]"));
        c.seal();
        assertThrows(IllegalStateException.class, () -> c.addGroup("late", "", false));
        c.close();
        c.close();
        assertThrows(IllegalStateException.class, () -> c.toolsList(null));
    }

    @Test
    void errorsStayOnTheCallingThread() throws Exception {
        try (ToolCatalog c = sample()) {
            List<Throwable> failures = new ArrayList<>();
            List<Thread> threads = new ArrayList<>();
            for (int t = 0; t < 6; t++) {
                String tool = "missing_" + t;
                Thread thread = new Thread(() -> {
                    try {
                        for (int i = 0; i < 200; i++) {
                            ToolCatalog.CallException e = assertThrows(ToolCatalog.CallException.class,
                                () -> c.resolveCall("{\"name\":\"" + tool + "\"}"));
                            assertTrue(e.getMessage().contains(tool), e.getMessage());
                        }
                    } catch (Throwable e) {
                        synchronized (failures) {
                            failures.add(e);
                        }
                    }
                });
                threads.add(thread);
                thread.start();
            }
            for (Thread thread : threads) thread.join();
            assertEquals(List.of(), failures);
        }
    }
}
