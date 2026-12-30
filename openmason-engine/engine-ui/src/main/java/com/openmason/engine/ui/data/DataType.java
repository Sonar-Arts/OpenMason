package com.openmason.engine.ui.data;

import com.openmason.engine.ui.runtime.Wire;

import java.util.Collections;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.Objects;

/**
 * Schema of a value the host exposes to UI (#289): a scalar of a format {@link ValueType}, an
 * object with named fields, or a list whose items have an identity field. Bindings, scripts
 * and actions are checked against these, so a mismatch is a diagnostic with context rather
 * than a wrong value on screen.
 *
 * <p>{@code null} only fits a {@link #nullable()} type. {@link #ANY} accepts everything (fixture
 * data whose shape nobody declared).
 */
public sealed interface DataType {

    DataType ANY = new Any();

    boolean nullable();

    /** The same type, accepting {@code null}. */
    DataType orNull();

    /** @return {@code null} when {@code value} fits, else what is wrong with it (names the member) */
    default String problem(UiValue value) {
        return NativeData.typeProblem(wire(), value);
    }

    /** As it crosses to native code: {@code "int?"}, {@code {fields, nullable}} or {@code {item, identity, nullable}}. */
    default UiValue wire() {
        return switch (this) {
            case Any a -> UiValue.of("any");
            case Scalar s -> UiValue.of(s.kind().wire() + (s.nullable() ? "?" : ""));
            case Obj o -> {
                Map<String, UiValue> types = new LinkedHashMap<>();
                o.fields().forEach((name, type) -> types.put(name, type.wire()));
                yield Wire.object("fields", new UiValue.Obj(types), "nullable", UiValue.of(o.nullable()));
            }
            case ListOf l -> Wire.object("item", l.item().wire(), "identity",
                l.identity() == null ? null : UiValue.of(l.identity()), "nullable", UiValue.of(l.nullable()));
        };
    }

    static DataType of(ValueType kind) {
        return new Scalar(kind, false);
    }

    static DataType bool() {
        return of(ValueType.BOOL);
    }

    static DataType integer() {
        return of(ValueType.INT);
    }

    static DataType number() {
        return of(ValueType.NUMBER);
    }

    static DataType string() {
        return of(ValueType.STRING);
    }

    /** An object; field order is declaration order. */
    static Obj object(Map<String, DataType> fields) {
        return new Obj(fields, false);
    }

    static Obj object(Object... nameTypePairs) {
        Map<String, DataType> fields = new LinkedHashMap<>();
        for (int i = 0; i < nameTypePairs.length; i += 2) {
            fields.put((String) nameTypePairs[i], (DataType) nameTypePairs[i + 1]);
        }
        return object(fields);
    }

    /**
     * A list of {@code item}s identified by their {@code identity} field ({@code null}: by index,
     * so rows cannot keep selection or state across reorders).
     */
    static ListOf list(DataType item, String identity) {
        return new ListOf(item, identity, false);
    }

    record Scalar(ValueType kind, boolean nullable) implements DataType {
        public Scalar {
            Objects.requireNonNull(kind, "kind");
            if (kind == ValueType.LIST || kind == ValueType.OBJECT) {
                throw new IllegalArgumentException("use DataType.list/object for " + kind.wire());
            }
        }

        @Override
        public DataType orNull() {
            return new Scalar(kind, true);
        }
    }

    record Obj(Map<String, DataType> fields, boolean nullable) implements DataType {
        public Obj {
            fields = Collections.unmodifiableMap(new LinkedHashMap<>(fields));
        }

        @Override
        public DataType orNull() {
            return new Obj(fields, true);
        }
    }

    record ListOf(DataType item, String identity, boolean nullable) implements DataType {
        public ListOf {
            Objects.requireNonNull(item, "item");
        }

        @Override
        public DataType orNull() {
            return new ListOf(item, identity, true);
        }
    }

    record Any() implements DataType {
        @Override
        public boolean nullable() {
            return true;
        }

        @Override
        public DataType orNull() {
            return this;
        }
    }
}
