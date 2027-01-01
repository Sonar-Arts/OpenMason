package com.openmason.engine.ui.data;

/**
 * Types of component parameters, events, graph variables and graph data ports. Each maps to
 * one JSON shape so a literal can be checked without knowing the widget or node registry.
 */
public enum ValueType {
    BOOL("bool"),
    INT("int"),
    NUMBER("number"),
    STRING("string"),
    /** {@code #RRGGBB} or {@code #RRGGBBAA}, uppercase or lowercase hex. */
    COLOR("color"),
    /** A dependency id or in-archive asset reference string. */
    ASSET("asset"),
    LIST("list"),
    OBJECT("object");

    private final String wire;

    ValueType(String wire) {
        this.wire = wire;
    }

    /** The word documents and native code write. */
    public String wire() {
        return wire;
    }
}
