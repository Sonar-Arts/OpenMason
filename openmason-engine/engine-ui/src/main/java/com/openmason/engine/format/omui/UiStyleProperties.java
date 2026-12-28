package com.openmason.engine.format.omui;

import com.openmason.engine.format.omui.io.NativeAuthor;

import java.util.Collections;
import java.util.Map;
import java.util.Set;
import java.util.SortedSet;
import java.util.TreeSet;

/**
 * The style properties of schema 1.0 and the JSON value each accepts. Layout properties are
 * style properties (Unity convention) and follow {@code flex-1} (Yoga v3.2.1, frozen by #283).
 *
 * <p>Value grammar: a JSON number is a length in logical pixels (or a plain number for
 * unitless properties); a string is a keyword, {@code N%}, {@code #RRGGBB[AA]},
 * {@code var(--token)} or, for asset properties, a reference. Box lengths (size, position, margin,
 * padding, border widths, gaps, {@code border-radius}), {@code font-size} and the shadow offsets also
 * take {@code Ndpx}: device pixels that the UI scale never multiplies, the constants legacy renderers
 * drew with (feature {@code ui-masonry}). Custom properties
 * ({@code --name}) accept any value. Unknown property names are a warning, not an error.
 */
public final class UiStyleProperties {

    public enum Kind {
        /** number (px), {@code N%}, {@code auto} */
        LENGTH,
        /** number (px), {@code N%} — no {@code auto} (padding, border, gap, insets for border) */
        LENGTH_NO_AUTO,
        /** plain number */
        NUMBER,
        /** number in [0, 1] */
        UNIT_INTERVAL,
        COLOR,
        /** in-archive or dependency reference, or {@code none} */
        ASSET,
        STRING,
        KEYWORD,
        /**
         * A theme entry name (#384): {@code auto}/{@code none} or a bare engine name or a namespaced
         * game name ({@code game:hotbar}). The format checks the spelling; whether the host's theme
         * has the entry is a runtime diagnostic ({@code UNKNOWN_SURFACE}/{@code UNKNOWN_SYMBOL}).
         */
        NAME
    }

    public record Spec(Kind kind, Set<String> keywords) {
    }

    private static final Map<String, Vocabulary.Property> ALL = Vocabulary.get().style();
    private static final SortedSet<String> NAMES = Collections.unmodifiableSortedSet(new TreeSet<>(ALL.keySet()));

    private UiStyleProperties() {
    }

    /** What {@code property} takes, or null for a custom or unknown one. */
    public static Spec spec(String property) {
        Vocabulary.Property p = ALL.get(property);
        return p == null ? null : new Spec(p.kind(), p.keywords());
    }

    /** Every known property, sorted. */
    public static SortedSet<String> names() {
        return NAMES;
    }

    /** Whether {@code property} is a variable ({@code --name}). */
    public static boolean isCustom(String property) {
        return property.startsWith("--") && property.length() > 2 && UiSelectors.isIdent(property);
    }

    /** Whether {@code value} can name something of a theme: {@code name} or {@code namespace:name}. */
    public static boolean isThemeName(String value) {
        return value != null && NativeAuthor.<Boolean>ask(boolean.class, "is_theme_name", value);
    }

    /** Names a theme cannot take: they mean something of their own. */
    public static boolean isReservedThemeName(String value) {
        return "auto".equals(value) || "none".equals(value);
    }

    /** Why {@code value} does not fit {@code property}, or null; null for unknown properties. */
    public static String problem(String property, UiValue value) {
        return NativeAuthor.ask(String.class, "style_problem", property, value);
    }
}
