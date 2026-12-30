package com.openmason.engine.ui.data;

import com.openmason.engine.ui.runtime.Wire;

import java.util.Objects;

/**
 * One typed value (#289) that game code replaces when the thing it mirrors changes. Setting a value that does not fit the
 * type throws; setting the value it has reaches nobody.
 *
 * <p>From another thread {@link #post}: only the last post of a frame counts, so a producer that changes every tick costs
 * one UI update a frame, and a value set on the UI thread supersedes a post that still waits.
 */
public final class DataCell extends DataSource {

    private final DataType type;

    public DataCell(DataType type, UiValue initial) {
        this(type, DataState.ready(initial));
    }

    /** @throws IllegalArgumentException for a value that does not fit the type */
    public DataCell(DataType type, DataState initial) {
        super(Wire.array(type.wire(), initial.wire()));
        this.type = type;
    }

    @Override
    public DataType type() {
        return type;
    }

    /** The current value, or {@code null} unless ready. */
    public UiValue value() {
        return state().valueOrNull();
    }

    public void set(UiValue value) {
        setState(DataState.ready(value));
    }

    /**
     * @throws IllegalArgumentException for a value that does not fit the type
     * @throws IllegalStateException    off the UI thread
     */
    public void setState(DataState next) {
        change(next.wire());
    }

    /**
     * Any thread: {@link #setState} at the next drain. The value is checked there, so a server tick or a network handler
     * never gets an exception for a host bug: one that does not fit is logged and turns the cell
     * {@link DataState.Failed failed} until the next one that does.
     *
     * @throws IllegalStateException when the cell is not registered with a host
     */
    public void post(DataState next) {
        postChange(Objects.requireNonNull(next, "next").wire());
    }

    public void post(UiValue value) {
        post(DataState.ready(value));
    }
}
