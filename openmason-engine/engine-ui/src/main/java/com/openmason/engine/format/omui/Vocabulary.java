package com.openmason.engine.format.omui;

import com.openmason.engine.format.omui.io.NativeAuthor;

import java.util.Map;
import java.util.Set;

/** The tables of the format's words, read once from the native side ({@code ui_author/src/vocabulary.cpp}). */
record Vocabulary(Map<String, Property> style, Map<String, String> propFeatures, Map<String, Widget> widgets) {

    record Property(UiStyleProperties.Kind kind, Set<String> keywords) {
    }

    record Widget(int version, String feature) {
    }

    private static final class Loaded {
        static final Vocabulary ALL = NativeAuthor.ask(Vocabulary.class, "vocabulary");
    }

    static Vocabulary get() {
        return Loaded.ALL;
    }
}
