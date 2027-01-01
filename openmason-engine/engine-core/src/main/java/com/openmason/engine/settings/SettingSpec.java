package com.openmason.engine.settings;

import java.util.List;
import java.util.Map;
import java.util.Objects;

/**
 * What a host declares about one setting: its key in the file, its type, its default and the values it may take. The
 * rules themselves are the native store's ({@code mason/settings.h}).
 *
 * @param <T> {@link Boolean}, {@link Integer}, {@link Float}, {@link String} or, for {@link #lists}, a map
 */
public final class SettingSpec<T> {

    /** In the native order ({@code MST_BOOL} ...). */
    public enum Type { BOOL, INT, FLOAT, TEXT, LISTS }

    static final int IGNORE_CASE = 1, REQUIRED = 2, OPTIONAL = 4, OMIT_DEFAULT = 8, RETIRED = 16;

    private final String name;
    private final Type type;
    private final T initial;
    private final double min, max, step;
    private final List<String> choices;
    private final int flags;

    private SettingSpec(String name, Type type, T initial, double min, double max, double step, List<String> choices,
                        int flags) {
        this.name = Objects.requireNonNull(name, "name");
        this.type = type;
        this.initial = initial;
        this.min = min;
        this.max = max;
        this.step = step;
        this.choices = choices;
        this.flags = flags;
    }

    private static <T> SettingSpec<T> of(String name, Type type, T initial, int flags) {
        return new SettingSpec<>(name, type, initial, Double.NEGATIVE_INFINITY, Double.POSITIVE_INFINITY, 0, List.of(),
            flags);
    }

    public static SettingSpec<Boolean> bool(String name, boolean initial) {
        return of(name, Type.BOOL, initial, 0);
    }

    public static SettingSpec<Integer> integer(String name, int initial) {
        return of(name, Type.INT, initial, 0);
    }

    public static SettingSpec<Float> number(String name, float initial) {
        return of(name, Type.FLOAT, initial, 0);
    }

    public static SettingSpec<String> text(String name, String initial) {
        return of(name, Type.TEXT, Objects.requireNonNull(initial, "initial"), 0);
    }

    /** A text that may be missing: {@code null}, which a blank text also means. */
    public static SettingSpec<String> optionalText(String name) {
        return of(name, Type.TEXT, null, OPTIONAL);
    }

    /** One of {@code choices}; anything else becomes the default. */
    public static SettingSpec<String> choice(String name, String initial, List<String> choices) {
        return new SettingSpec<>(name, Type.TEXT, Objects.requireNonNull(initial, "initial"), Double.NEGATIVE_INFINITY,
            Double.POSITIVE_INFINITY, 0, List.copyOf(choices), 0);
    }

    /** Named lists of texts (key bindings), none by default. */
    public static SettingSpec<Map<String, List<String>>> lists(String name) {
        return of(name, Type.LISTS, Map.of(), 0);
    }

    /** Numbers: values outside {@code min .. max} are brought to its nearer end. */
    public SettingSpec<T> range(double min, double max) {
        return new SettingSpec<>(name, type, initial, min, max, step, choices, flags);
    }

    /** Numbers: values are rounded to {@code min} plus a multiple of {@code step}. */
    public SettingSpec<T> step(double step) {
        return new SettingSpec<>(name, type, initial, min, max, step, choices, flags);
    }

    /** Choices: found in any case, kept as declared. */
    public SettingSpec<T> ignoringCase() {
        return with(IGNORE_CASE);
    }

    /** Texts: a blank one becomes the default. */
    public SettingSpec<T> required() {
        return with(REQUIRED);
    }

    /** Not written to the file while it has its default. */
    public SettingSpec<T> omittedByDefault() {
        return with(OMIT_DEFAULT);
    }

    /** Read from the file but never written: an old key the host still converts. */
    public SettingSpec<T> retired() {
        return with(RETIRED);
    }

    /** All of the native flags at once ({@code MST_IGNORE_CASE} ...), for a declaration that comes from C++. */
    public SettingSpec<T> withFlags(int flags) {
        return new SettingSpec<>(name, type, initial, min, max, step, choices, flags);
    }

    private SettingSpec<T> with(int flag) {
        return new SettingSpec<>(name, type, initial, min, max, step, choices, flags | flag);
    }

    public String name() {
        return name;
    }

    public Type type() {
        return type;
    }

    T initial() {
        return initial;
    }

    public double min() {
        return min;
    }

    public double max() {
        return max;
    }

    double step() {
        return step;
    }

    /** The values a text may take; empty = any. */
    public List<String> choices() {
        return choices;
    }

    int flags() {
        return flags;
    }
}
