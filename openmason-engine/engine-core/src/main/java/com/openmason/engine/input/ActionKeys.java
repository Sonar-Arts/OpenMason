package com.openmason.engine.input;

import com.openmason.engine.abi.InputAbi;

/** The keys of an {@link ActionMap}'s actions, polled through {@link KeyEdges}. Any key of an action will do, whatever modifiers are held. */
public final class ActionKeys<A> {

    private final ActionMap<A> bindings;
    private final KeyEdges edges;

    public ActionKeys(ActionMap<A> bindings, KeyEdges edges) {
        this.bindings = bindings;
        this.edges = edges;
    }

    public boolean held(A action) {
        return InputAbi.mip_action_down(edges.keys, bindings.map, bindings.set.indexOf(action)) != 0;
    }

    /** True on the poll where one goes down. */
    public boolean pressedOnce(A action) {
        return InputAbi.mip_action_pressed(edges.keys, bindings.map, bindings.set.indexOf(action)) != 0;
    }

    /** A key that is still held counts as pressed again. */
    public void reset(A action) {
        InputAbi.mip_action_forget(edges.keys, bindings.map, bindings.set.indexOf(action));
    }
}
