package com.openmason.engine.ui.data;

import java.util.Collections;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.Objects;

/**
 * Immutable JSON-like value: what a host's data, action arguments and document properties are made of.
 *
 * <p>Numbers are a single kind, IEEE-754 binary64 ({@link Num}). {@code -0.0} is normalized to {@code 0.0}; NaN and
 * infinities cannot be represented. Object equality ignores key order.
 */
public sealed interface UiValue {

    Null NULL = new Null();
    Bool TRUE = new Bool(true);
    Bool FALSE = new Bool(false);

    static Str of(String value) {
        return new Str(value);
    }

    static Num of(double value) {
        return new Num(value);
    }

    static Bool of(boolean value) {
        return value ? TRUE : FALSE;
    }

    record Null() implements UiValue {
    }

    record Bool(boolean value) implements UiValue {
    }

    record Num(double value) implements UiValue {
        public Num {
            if (!Double.isFinite(value)) {
                throw new IllegalArgumentException("UI values cannot hold " + value);
            }
            if (value == 0.0) {
                value = 0.0; // folds -0.0
            }
        }

        /** @return true when the value is integral and exactly representable as a long */
        public boolean isIntegral() {
            return value == Math.rint(value) && Math.abs(value) <= (1L << 53);
        }
    }

    record Str(String value) implements UiValue {
        public Str {
            requireText(value);
        }
    }

    /** Rejects unpaired surrogates: they have no UTF-8 encoding and no code-point order. */
    private static String requireText(String s) {
        Objects.requireNonNull(s, "string");
        for (int i = 0; i < s.length(); i++) {
            char c = s.charAt(i);
            if (Character.isHighSurrogate(c) && i + 1 < s.length() && Character.isLowSurrogate(s.charAt(i + 1))) {
                i++;
            } else if (Character.isSurrogate(c)) {
                throw new IllegalArgumentException("Unpaired surrogate U+" + Integer.toHexString(c).toUpperCase()
                        + " in string");
            }
        }
        return s;
    }

    record Arr(List<UiValue> items) implements UiValue {
        public Arr {
            items = List.copyOf(items);
        }
    }

    /** A JSON object. Iteration order is the order it was built in. */
    record Obj(Map<String, UiValue> fields) implements UiValue {
        public static final Obj EMPTY = new Obj(Map.of());

        public Obj {
            Map<String, UiValue> copy = new LinkedHashMap<>();
            fields.forEach((k, v) -> copy.put(requireText(k), Objects.requireNonNull(v, k)));
            fields = Collections.unmodifiableMap(copy);
        }

        public UiValue get(String key) {
            return fields.get(key);
        }

        public boolean isEmpty() {
            return fields.isEmpty();
        }
    }
}
