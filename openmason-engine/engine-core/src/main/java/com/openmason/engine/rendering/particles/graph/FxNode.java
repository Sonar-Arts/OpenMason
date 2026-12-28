package com.openmason.engine.rendering.particles.graph;

import com.openmason.engine.rendering.particles.wire.FxWire;
import java.util.List;
import java.util.Objects;

/**
 * One operator of a module: SSA — it has an id, reads earlier nodes of the same module by id, and is evaluated
 * once. {@code values} carries constants (CONST, CURVE keys); {@code attribute} names what READ/WRITE touch.
 *
 * @param id        unique within its module
 * @param op        the operator
 * @param inputs    ids of earlier nodes in the same module ({@link FxOp#arity} of them)
 * @param values    numbers the op takes (empty when none)
 * @param attribute READ/WRITE target, else null
 */
public record FxNode(String id, FxOp op, List<String> inputs, List<Float> values, String attribute) {

    public FxNode(String id, FxOp op, List<String> inputs, List<Float> values, String attribute) {
        this.id = Objects.requireNonNull(id, "id");
        this.op = Objects.requireNonNull(op, "op");
        this.inputs = List.copyOf(inputs == null ? List.of() : inputs);
        this.values = List.copyOf(values == null ? List.of() : values);
        this.attribute = attribute;
        FxWire.check(FxWire.Kind.NODE, this, FxWire::put);
    }

    // ---- terse factories for building graphs in code ----

    public static FxNode constant(String id, float v) {
        return new FxNode(id, FxOp.CONST, List.of(), List.of(v), null);
    }

    public static FxNode constant(String id, float x, float y, float z) {
        return new FxNode(id, FxOp.CONST, List.of(), List.of(x, y, z), null);
    }

    public static FxNode read(String id, String attribute) {
        return new FxNode(id, FxOp.READ, List.of(), List.of(), attribute);
    }

    public static FxNode write(String id, String attribute, String value) {
        return new FxNode(id, FxOp.WRITE, List.of(value), List.of(), attribute);
    }

    public static FxNode op(String id, FxOp op, String... inputs) {
        return new FxNode(id, op, List.of(inputs), List.of(), null);
    }

    public static FxNode curve(String id, String input, float... keys) {
        Float[] boxed = new Float[keys.length];
        for (int i = 0; i < keys.length; i++) {
            boxed[i] = keys[i];
        }
        return new FxNode(id, FxOp.CURVE, List.of(input), List.of(boxed), null);
    }
}
