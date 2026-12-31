package com.openmason.engine.rendering.frame;

import org.junit.jupiter.api.AfterEach;
import org.junit.jupiter.api.BeforeEach;
import org.junit.jupiter.api.Test;

import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.List;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertThrows;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/**
 * Declaring passes through the binding, without GL. What a frame does with them (the baseline, the shared copies,
 * the guard) is covered natively over a fake GL (ctest {@code frame_graph}) and on a real one by
 * {@link FrameGraphGlTest}.
 */
class FrameGraphTest {

    private static final Path HEADER = Path.of("../cenda/native/kernels/include/mason/frame.h");
    private static final FrameGraph.Body NOTHING = pass -> { };

    private FrameGraph graph;

    @BeforeEach
    void create() {
        assumeTrue(FrameGraph.isAvailable(), FrameGraph.unavailableReason());
        graph = new FrameGraph();
    }

    @AfterEach
    void close() {
        if (graph != null) graph.close();
    }

    @Test
    void constantsMatchTheHeader() throws IOException {
        assumeTrue(Files.exists(HEADER), "the Cenda sources are not next to this module");
        String header = Files.readString(HEADER);
        assertEquals(com.openmason.engine.abi.FrameAbi.MFG_ABI_VERSION, value(header, "#define MFG_ABI_VERSION\\s+(-?\\d+)"));
        assertEquals(FrameGraph.DEPTH, value(header, "MFG_SCENE_DEPTH = (-?\\d+)"));
        assertEquals(FrameGraph.COLOR, value(header, "MFG_SCENE_COLOR = (-?\\d+)"));
        assertEquals(FrameGraph.ERR_ARG, value(header, "MFG_ERR_ARG = (-?\\d+)"));
    }

    private static int value(String header, String pattern) {
        Matcher m = Pattern.compile(pattern).matcher(header);
        assertTrue(m.find(), pattern);
        return Integer.parseInt(m.group(1));
    }

    @Test
    void passesRunInTheOrderTheyWereDeclaredOrInserted() {
        graph.add("opaque", FrameGraph.NONE, FrameGraph.DEPTH | FrameGraph.COLOR, NOTHING);
        graph.add("water", FrameGraph.DEPTH, FrameGraph.COLOR, NOTHING);
        graph.insertBefore("opaque", "shadow", 0, 0, () -> true, NOTHING);
        graph.insertAfter("water", "post", FrameGraph.COLOR, FrameGraph.COLOR, () -> true, NOTHING);
        assertEquals(List.of("shadow", "opaque", "water", "post"), graph.order());
        graph.remove("water");
        assertEquals(List.of("shadow", "opaque", "post"), graph.order());
        graph.add("water", 0, 0, NOTHING); // a removed name is free again
        assertEquals(List.of("shadow", "opaque", "post", "water"), graph.order());
    }

    @Test
    void aRefusedDeclarationSaysWhyAndChangesNothing() {
        graph.add("a", 0, 0, NOTHING);
        assertTrue(assertThrows(IllegalArgumentException.class, () -> graph.add("a", 0, 0, NOTHING))
                .getMessage().contains("already declared"));
        assertTrue(assertThrows(IllegalArgumentException.class,
                () -> graph.insertAfter("nowhere", "b", 0, 0, () -> true, NOTHING)).getMessage().contains("nowhere"));
        assertThrows(IllegalArgumentException.class, () -> graph.add("", 0, 0, NOTHING));
        assertThrows(IllegalArgumentException.class, () -> graph.add("b", 8, 0, NOTHING));
        assertThrows(IllegalArgumentException.class, () -> graph.remove("b"));
        assertEquals(List.of("a"), graph.order());
        assertEquals(0, graph.gpuBytes());
    }

    @Test
    void aClosedGraphRefusesWork() {
        graph.close();
        graph.close();
        assertThrows(IllegalStateException.class, () -> graph.add("a", 0, 0, NOTHING));
    }
}
