package com.openmason.engine.ui.graph;

import com.openmason.engine.format.omui.io.NativeAuthor;
import com.openmason.engine.format.omui.io.WireTypes;

import java.util.List;
import java.util.Map;
import java.util.function.Function;
import java.util.stream.Collectors;

/** The node kinds the compiler knows (#291), by id. */
public final class NodeKinds {

    private static final Map<String, NodeKind> KINDS =
        NativeAuthor.<List<NodeKind>>ask(WireTypes.list(NodeKind.class), "graph_kinds").stream()
            .collect(Collectors.toUnmodifiableMap(NodeKind::id, Function.identity()));

    private NodeKinds() {
    }

    /** The kind with this id, or null. */
    public static NodeKind get(String id) {
        return KINDS.get(id);
    }
}
