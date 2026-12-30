package com.openmason.engine.ui.data;

import com.openmason.engine.ui.runtime.Wire;

import java.lang.foreign.MemorySegment;
import java.lang.ref.Reference;

/**
 * Data a host exposes under a root name (docs/ui-program/ui-data-binding.md): a {@link DataCell} or a
 * {@link DataCollection}. The value is native; documents hear of a change the moment it is made. UI thread only, but for
 * the posts: from the host's first drain on, a change on any other thread throws.
 */
public abstract sealed class DataSource permits DataCell, DataCollection {

    private final MemorySegment address;
    @SuppressWarnings("unused") // keeps it alive as long as its data is in use
    private UiHost host;

    DataSource(UiValue setup) {
        address = NativeData.openSource(this, setup);
    }

    public abstract DataType type();

    public DataState state() {
        return DataState.read(read((in, length, out) -> (long) NativeData.STATE.invokeExact(address, out)));
    }

    UiValue readItems() {
        return read((in, length, out) -> (long) NativeData.ITEMS.invokeExact(address, out));
    }

    private UiValue read(NativeData.ValueCall call) {
        try {
            return NativeData.ask(UiValue.NULL, call);
        } finally {
            Reference.reachabilityFence(this);
        }
    }

    /** How many documents watch it, for leak tests and diagnostics. */
    public int subscriberCount() {
        try {
            return (int) NativeData.down(() -> (int) NativeData.OBSERVERS.invokeExact(address));
        } finally {
            Reference.reachabilityFence(this);
        }
    }

    void attach(UiHost h) {
        host = h;
    }

    UiValue address() {
        return UiValue.of(address.address());
    }

    void change(UiValue state) {
        try {
            NativeData.down(state, (in, length, out) -> (int) NativeData.SET.invokeExact(address, in, length));
        } finally {
            Reference.reachabilityFence(this);
        }
    }

    void postChange(UiValue state) {
        try {
            NativeData.down(state, (in, length, out) -> (int) NativeData.POST.invokeExact(address, in, length));
        } finally {
            Reference.reachabilityFence(this);
        }
    }

    boolean edit(UiValue... change) {
        try {
            return NativeData.down(Wire.array(change),
                (in, length, out) -> (int) NativeData.EDIT.invokeExact(address, in, length)) != 0;
        } finally {
            Reference.reachabilityFence(this);
        }
    }
}
