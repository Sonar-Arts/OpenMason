package com.openmason.engine.format.omui;

import com.openmason.engine.format.omui.io.NativeAuthor;

import java.util.Set;

/**
 * Syntax of USS-like selectors (#287 owns matching and specificity):
 *
 * <pre>
 * list      := selector ( "," selector )*
 * selector  := compound ( combinator compound )*
 * combinator:= whitespace (descendant) | ">" (child), optionally surrounded by whitespace
 * compound  := "*" | Type? ( "." ident | "#" ident | ":" state )+ | Type
 * Type      := [A-Z][A-Za-z0-9]*          (built-in widget type; namespaced types are
 *                                          matched by class instead)
 * ident     := [A-Za-z_-][A-Za-z0-9_-]*
 * state     := hover | active | focus | disabled | checked | a declared custom state
 *              | focus-visible | invalid   (with the ui-input feature, #288)
 * </pre>
 */
public final class UiSelectors {

    private UiSelectors() {
    }

    /** Why the selector list is invalid, or null. {@code customStates}: what the sheet declares. */
    public static String problem(String list, Set<String> customStates) {
        return NativeAuthor.ask(String.class, "selector_problem", list, customStates);
    }

    /** Whether {@code s} can name a node, class, state, slot, parameter or port. */
    public static boolean isIdent(String s) {
        return s != null && NativeAuthor.<Boolean>ask(boolean.class, "is_identifier", s);
    }
}
