package com.openmason.engine.rendering.particles.graph;

import com.openmason.engine.rendering.particles.wire.FxWire;
import java.util.List;
import java.util.Objects;

/**
 * One entry of a stage's stack: either a <b>built-in</b> module ({@link #builtin} names it, no nodes — the compiler
 * lowers it from the effect's own fields, e.g. {@code forces} = gravity + wind + drag) or a <b>custom</b> module
 * (a small graph of {@link FxNode}s).
 *
 * @param name    label (diagnostics, editors)
 * @param builtin built-in module id, or null for a custom module
 * @param nodes   the custom module's operators, in evaluation order (empty for a built-in)
 */
public record FxModule(String name, String builtin, List<FxNode> nodes) {

    public FxModule(String name, String builtin, List<FxNode> nodes) {
        this.name = Objects.requireNonNull(name, "name");
        this.builtin = builtin;
        this.nodes = List.copyOf(nodes == null ? List.of() : nodes);
        FxWire.check(FxWire.Kind.MODULE, this, FxWire::put);
    }

    public static FxModule builtin(String id) {
        return new FxModule(id, id, List.of());
    }

    public static FxModule custom(String name, FxNode... nodes) {
        return new FxModule(name, null, List.of(nodes));
    }

    public boolean isBuiltin() {
        return builtin != null;
    }
}
