package com.openmason.engine.format.omui.io;

import com.openmason.engine.format.omui.UiDiagnostics;
import com.openmason.engine.format.omui.UiValue;

/**
 * Strict JSON for {@link UiValue}s and the one text each is written as (wire contract section 3): native
 * ({@code ui_author/src/json.cpp}).
 */
public final class CanonicalJson {

    /** Deepest nesting {@link #parse} accepts. */
    public static final int MAX_DEPTH = 256;

    private CanonicalJson() {
    }

    /** The value, objects key-sorted; null with an error in {@code diagnostics} for anything the contract refuses. */
    public static UiValue parse(byte[] bytes, String entry, UiDiagnostics diagnostics) {
        return NativeAuthor.find(UiValue.class, diagnostics, "json_parse", bytes, entry);
    }

    /** Canonical bytes of {@code value}; objects keep their order. */
    public static byte[] write(UiValue value) {
        return NativeAuthor.ask(byte[].class, "json_write", value);
    }

    /** A number as canonical JSON has it. */
    public static String number(double v) {
        return NativeAuthor.ask(String.class, "number_text", v);
    }
}
