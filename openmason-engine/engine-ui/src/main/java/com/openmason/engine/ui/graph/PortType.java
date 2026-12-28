package com.openmason.engine.ui.graph;

import com.openmason.engine.format.omui.UiValue;
import com.openmason.engine.format.omui.ValueType;
import com.openmason.engine.format.omui.WireEnum;
import com.openmason.engine.format.omui.io.NativeAuthor;
import com.openmason.engine.format.omui.io.WireTypes;

import java.util.Map;

/**
 * The type of a graph port (#291): {@link #EXEC} for execution flow, a value type for data, or {@link #ANY}. Value
 * types are the format's {@link ValueType}s, so graph variables, component parameters, signal arguments and data ports
 * share one vocabulary and one wire spelling.
 */
public enum PortType implements WireEnum {
    EXEC("exec", null),
    ANY("any", null),
    BOOL("bool", ValueType.BOOL),
    INT("int", ValueType.INT),
    NUMBER("number", ValueType.NUMBER),
    STRING("string", ValueType.STRING),
    COLOR("color", ValueType.COLOR),
    ASSET("asset", ValueType.ASSET),
    LIST("list", ValueType.LIST),
    OBJECT("object", ValueType.OBJECT);

    /** How a value of one type reaches a port of another. */
    public enum Assign {
        /** Same representation: passed as is. */
        DIRECT,
        /** Rendered with {@code tostring} (numbers and booleans into text ports). */
        TO_STRING,
        /** Not connectable. */
        NONE
    }

    /** The compiler's table: output type, then input type. */
    private static final class Links {
        static final Map<String, Map<String, Assign>> ALL =
            NativeAuthor.ask(WireTypes.map(WireTypes.map(Assign.class)), "graph_assign");
    }

    private final String wire;
    private final ValueType value;

    PortType(String wire, ValueType value) {
        this.wire = wire;
        this.value = value;
    }

    @Override
    public String wire() {
        return wire;
    }

    public static PortType of(ValueType t) {
        for (PortType p : values()) {
            if (p.value == t) {
                return p;
            }
        }
        throw new IllegalArgumentException("no port type for " + t);
    }

    /** Whether, and how, an output of type {@code from} may feed an input of this type. */
    public Assign accepts(PortType from) {
        return Links.ALL.get(from.wire).get(wire);
    }

    /** Whether a literal fits this type ({@code null} always fits a data port). */
    public boolean acceptsLiteral(UiValue v) {
        return this == ANY || this != EXEC && value.accepts(v);
    }
}
