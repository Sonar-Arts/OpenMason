package com.openmason.engine.ui.data;

import com.openmason.engine.format.omui.UiValue;
import com.openmason.engine.settings.Setting;

/**
 * A {@link Setting} as UI data: its schema, its value and what a document may write to it. A settings contract is a list
 * of settings read through this.
 */
public final class SettingData {

    private SettingData() {
    }

    /** @throws IllegalArgumentException for named lists, which have no fixed schema */
    public static DataType type(Setting<?> setting) {
        return switch (setting.spec().type()) {
            case BOOL -> DataType.bool();
            case INT -> DataType.integer();
            case FLOAT -> DataType.number();
            case TEXT -> DataType.string();
            case LISTS -> throw new IllegalArgumentException(setting.name() + " is not a single value");
        };
    }

    public static UiValue read(Setting<?> setting) {
        return switch (setting.get()) {
            case Boolean b -> UiValue.of(b);
            case Integer i -> UiValue.of(i);
            case Float f -> number(f);
            case String s -> UiValue.of(s);
            case null, default -> UiValue.NULL;
        };
    }

    /** What is wrong with {@code value} for this setting, worded to follow its name, or null. */
    public static <T> String problem(Setting<T> setting, UiValue value) {
        String wrongType = type(setting).problem(value);
        if (wrongType != null) return wrongType;
        T converted = convert(setting, value);
        String broken = setting.problem(converted);
        boolean cut = converted instanceof Integer i && value instanceof UiValue.Num n && i != Math.round(n.value());
        return broken == null && cut ? "is too large" : broken;
    }

    /** Sets {@code value}, which has no {@link #problem}. Returns whether the setting changed. */
    public static <T> boolean write(Setting<T> setting, UiValue value) {
        return setting.set(convert(setting, value));
    }

    /** A float as its shortest decimal ({@code 1.1f} reads 1.1), so it comes back from a document unchanged. */
    public static UiValue number(float value) {
        return Float.isFinite(value) ? UiValue.of(Double.parseDouble(Float.toString(value))) : UiValue.of(0);
    }

    @SuppressWarnings("unchecked") // the value has the type the setting's spec names
    private static <T> T convert(Setting<T> setting, UiValue value) {
        return (T) switch (setting.spec().type()) {
            case BOOL -> value instanceof UiValue.Bool b && b.value();
            case INT -> value instanceof UiValue.Num n
                ? Math.clamp(Math.round(n.value()), Integer.MIN_VALUE, Integer.MAX_VALUE) : 0;
            case FLOAT -> value instanceof UiValue.Num n ? (float) n.value() : 0f;
            case TEXT, LISTS -> value instanceof UiValue.Str s ? s.value() : "";
        };
    }
}
