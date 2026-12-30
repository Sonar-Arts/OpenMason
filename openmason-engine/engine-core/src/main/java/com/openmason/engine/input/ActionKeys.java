package com.openmason.engine.input;

import com.openmason.engine.cenda.NativeApi;

/** The keys of an {@link ActionMap}'s actions, polled through {@link KeyEdges}. Any key of an action will do, whatever modifiers are held. */
public final class ActionKeys<A> {

    private final ActionMap<A> bindings;
    private final KeyEdges edges;

    public ActionKeys(ActionMap<A> bindings, KeyEdges edges) {
        this.bindings = bindings;
        this.edges = edges;
    }

    public boolean held(A action) {
        try {
            return (int) MasonInput.ACTION_DOWN.invokeExact(edges.keys, bindings.map, bindings.set.indexOf(action)) != 0;
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** True on the poll where one goes down. */
    public boolean pressedOnce(A action) {
        try {
            return (int) MasonInput.ACTION_PRESSED.invokeExact(edges.keys, bindings.map, bindings.set.indexOf(action)) != 0;
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** A key that is still held counts as pressed again. */
    public void reset(A action) {
        try {
            MasonInput.ACTION_FORGET.invokeExact(edges.keys, bindings.map, bindings.set.indexOf(action));
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }
}
