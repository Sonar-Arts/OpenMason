package com.openmason.engine.ui.runtime;

import com.openmason.engine.format.omui.UiValue;

import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Locale;
import java.util.Map;
import java.util.function.Function;

/** Reading and building the values that cross to the native runtime. What is absent reads as nothing. */
public final class Wire {

    private Wire() {
    }

    public static UiValue get(UiValue v, String field) {
        UiValue f = v instanceof UiValue.Obj o ? o.get(field) : null;
        return f == null ? UiValue.NULL : f;
    }

    /** The items of an array. An empty array and an empty object encode alike. */
    public static List<UiValue> items(UiValue v) {
        return v instanceof UiValue.Arr a ? a.items() : List.of();
    }

    /** The item at {@code i}; nothing when there is none. */
    public static UiValue item(UiValue v, int i) {
        List<UiValue> items = items(v);
        return i < items.size() ? items.get(i) : UiValue.NULL;
    }

    public static Map<String, UiValue> fields(UiValue v) {
        return v instanceof UiValue.Obj o ? o.fields() : Map.of();
    }

    public static <T> List<T> list(UiValue v, Function<UiValue, T> read) {
        return items(v).stream().map(read).toList();
    }

    public static boolean flag(UiValue v) {
        return v instanceof UiValue.Bool b && b.value();
    }

    /** Null for anything but a string. */
    public static String text(UiValue v) {
        return v instanceof UiValue.Str s ? s.value() : null;
    }

    /** NaN for anything but a number. */
    public static double number(UiValue v) {
        return v instanceof UiValue.Num n ? n.value() : Double.NaN;
    }

    public static int whole(UiValue v) {
        return v instanceof UiValue.Num n ? (int) n.value() : 0;
    }

    public static UiRect rect(UiValue v) {
        List<UiValue> r = items(v);
        return r.size() != 4 ? UiRect.EMPTY : new UiRect(real(r.get(0)), real(r.get(1)), real(r.get(2)), real(r.get(3)));
    }

    public static float real(UiValue v) {
        return (float) number(v);
    }

    /** {@code POINTER_DOWN} as documents and the runtime write it: {@code pointer-down}, {@code screen_closed}. */
    public static UiValue word(Enum<?> e, char separator) {
        return UiValue.of(e.name().toLowerCase(Locale.ROOT).replace('_', separator));
    }

    /** The constant {@link #word} wrote; null for no word. */
    public static <E extends Enum<E>> E constant(Class<E> type, UiValue v) {
        String s = text(v);
        return s == null ? null : Enum.valueOf(type, s.toUpperCase(Locale.ROOT).replace('-', '_'));
    }

    public static UiValue array(UiValue... values) {
        return new UiValue.Arr(List.of(values));
    }

    public static UiValue texts(Iterable<String> values) {
        List<UiValue> out = new ArrayList<>();
        values.forEach(s -> out.add(UiValue.of(s)));
        return new UiValue.Arr(out);
    }

    /** An object from name, value pairs; a pair without a value is left out. */
    public static UiValue.Obj object(Object... pairs) {
        Map<String, UiValue> out = new LinkedHashMap<>();
        for (int i = 0; i < pairs.length; i += 2) {
            if (pairs[i + 1] != null) {
                out.put((String) pairs[i], (UiValue) pairs[i + 1]);
            }
        }
        return new UiValue.Obj(out);
    }

    public static UiValue orNull(UiValue v) {
        return v == null ? UiValue.NULL : v;
    }
}
