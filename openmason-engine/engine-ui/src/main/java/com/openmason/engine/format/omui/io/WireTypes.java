package com.openmason.engine.format.omui.io;

import com.openmason.engine.format.omui.UiBytes;
import com.openmason.engine.format.omui.UiDiagnostic;

import java.lang.reflect.ParameterizedType;
import java.lang.reflect.Type;
import java.util.List;
import java.util.Map;

/** The collection types that answers of {@link NativeAuthor} are read as. */
public final class WireTypes {

    public static final Type BYTES_BY_NAME = map(byte[].class);
    public static final Type UI_BYTES_BY_NAME = map(UiBytes.class);
    public static final Type DIAGNOSTICS = list(UiDiagnostic.class);
    public static final Type TEXTS = list(String.class);

    private WireTypes() {
    }

    public static Type list(Type of) {
        return new Of(List.class, of);
    }

    /** A map from text to {@code of}. */
    public static Type map(Type of) {
        return new Of(Map.class, String.class, of);
    }

    static Type of(Class<?> record, Type... arguments) {
        return new Of(record, arguments);
    }

    private record Of(Class<?> raw, Type... arguments) implements ParameterizedType {
        @Override
        public Type[] getActualTypeArguments() {
            return arguments;
        }

        @Override
        public Type getRawType() {
            return raw;
        }

        @Override
        public Type getOwnerType() {
            return null;
        }
    }
}
