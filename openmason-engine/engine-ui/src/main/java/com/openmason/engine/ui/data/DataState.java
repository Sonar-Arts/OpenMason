package com.openmason.engine.ui.data;

import com.openmason.engine.format.omui.UiValue;
import com.openmason.engine.ui.runtime.Wire;

import java.util.Objects;

/**
 * What a data source currently offers (#289). A binding shows {@link Ready} values; for every
 * other state it falls back to the target's authored or default value, so a screen never
 * paints a half-loaded or broken value as if it were real.
 */
public sealed interface DataState {

    DataState LOADING = new Loading();
    DataState MISSING = new Missing();

    static DataState ready(UiValue value) {
        return new Ready(value);
    }

    static DataState failed(String message) {
        return new Failed(message);
    }

    default boolean isReady() {
        return this instanceof Ready;
    }

    /** The value when ready, else {@code null}. */
    default UiValue valueOrNull() {
        return this instanceof Ready r ? r.value() : null;
    }

    /** A value; {@link UiValue#NULL} is a ready null (the source exists and says "nothing"). */
    /** As it crosses to the native scope. */
    default UiValue wire() {
        return switch (this) {
            case Ready r -> Wire.object("ready", r.value());
            case Loading l -> UiValue.of("loading");
            case Missing m -> UiValue.of("missing");
            case Failed f -> Wire.object("failed", UiValue.of(f.message()));
        };
    }

    static DataState read(UiValue v) {
        if (v instanceof UiValue.Str s) {
            return "loading".equals(s.value()) ? LOADING : MISSING;
        }
        String failed = Wire.text(Wire.get(v, "failed"));
        return failed != null ? failed(failed) : ready(Wire.get(v, "ready"));
    }

    record Ready(UiValue value) implements DataState {
        public Ready {
            Objects.requireNonNull(value, "value");
        }
    }

    /** Requested, not there yet. */
    record Loading() implements DataState {
    }

    /** No such source or member (an unloaded world, a field the schema has but the snapshot lacks). */
    record Missing() implements DataState {
    }

    record Failed(String message) implements DataState {
        public Failed {
            Objects.requireNonNull(message, "message");
        }
    }
}
