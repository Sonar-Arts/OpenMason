package com.openmason.engine.ui.data;

import com.openmason.engine.ui.runtime.Wire;

import java.util.List;

/**
 * A list whose items have an identity (#289). Edits reach documents as single changes, so a bound list view inserts,
 * removes, moves or rebinds single rows; {@link #setAll} compares a whole new list by identity and sends the same.
 *
 * <p>Threads as for {@link DataCell}.
 */
public final class DataCollection extends DataSource {

    private final DataType.ListOf type;

    /** @param type a list type with an identity field */
    public DataCollection(DataType.ListOf type) {
        super(Wire.array(type.wire()));
        this.type = type;
    }

    @Override
    public DataType.ListOf type() {
        return type;
    }

    /** While it is failed, the last good ones. */
    public List<UiValue> items() {
        return Wire.items(readItems());
    }

    public void add(UiValue item) {
        edit(UiValue.of("insert"), UiValue.NULL, item);
    }

    public void insert(int index, UiValue item) {
        edit(UiValue.of("insert"), UiValue.of(index), item);
    }

    /** Replaces the item with the same identity. */
    public void update(UiValue item) {
        edit(UiValue.of("update"), item);
    }

    /** @return false when no item has that identity */
    public boolean remove(String identity) {
        return edit(UiValue.of("remove"), UiValue.of(identity));
    }

    public void move(int from, int to) {
        edit(UiValue.of("move"), UiValue.of(from), UiValue.of(to));
    }

    /**
     * @throws IllegalArgumentException for a list that does not fit the type
     * @throws IllegalStateException    off the UI thread
     */
    public void setAll(List<UiValue> next) {
        change(whole(next));
    }

    /**
     * Any thread: {@link #setAll} at the next drain. As for {@link DataCell#post}, a list that does not fit fails the
     * collection there, not here.
     *
     * @throws IllegalStateException when the collection is not registered with a host
     */
    public void post(List<UiValue> next) {
        postChange(whole(next));
    }

    private static UiValue whole(List<UiValue> items) {
        return DataState.ready(new UiValue.Arr(items)).wire();
    }
}
