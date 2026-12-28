package com.openmason.engine.format.omui.io;

import com.openmason.engine.format.omui.UiDiagnostics;
import com.openmason.engine.format.omui.UiStyleSheet;
import com.openmason.engine.format.omui.UiValue;

/** One part of a document by itself: a style sheet, graph, clip or state machine as its JSON entry holds it. */
public final class PartCodec {

    private PartCodec() {
    }

    /**
     * The part {@code value} describes, what is wrong with it in {@code d}.
     *
     * @param entry the entry the part is stored in ({@code graphs/<id>.graph.json}): what kind it is, and its id
     */
    public static <T> T read(Class<T> type, String entry, UiValue value, UiDiagnostics d) {
        return NativeAuthor.find(type, d, "part_read", entry, value);
    }

    /** A style sheet that is a file of its own and shared by documents; null when it is not one. */
    public static UiStyleSheet styleSheet(byte[] bytes, String name, UiDiagnostics d) {
        return NativeAuthor.find(UiStyleSheet.class, d, "stylesheet_read", bytes, name);
    }
}
