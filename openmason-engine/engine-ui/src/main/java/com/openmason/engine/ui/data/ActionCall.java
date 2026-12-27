package com.openmason.engine.ui.data;

import com.openmason.engine.format.omui.UiValue;
import com.openmason.engine.ui.runtime.Wire;

import java.util.ArrayList;
import java.util.List;
import java.util.function.Consumer;

/** One action called from code: pending, then exactly one final state. */
public final class ActionCall {

    public enum State {
        PENDING,
        SUCCEEDED,
        FAILED,
        /** Superseded, or its document, world or caller went away. */
        CANCELLED,
        /** Never started: the same action was pending, or the scope was closed. */
        REJECTED
    }

    private final UiScope scope;
    private final long id;
    private final List<Consumer<ActionCall>> callbacks = new ArrayList<>();
    private State state = State.PENDING;
    private UiValue result;
    private String error;

    ActionCall(UiScope scope, long id) {
        this.scope = scope;
        this.id = id;
    }

    static ActionCall rejected(UiScope scope) {
        ActionCall c = new ActionCall(scope, 0);
        c.state = State.REJECTED;
        c.error = "scope closed";
        return c;
    }

    long id() {
        return id;
    }

    /** {@code [id, state, result, error]} */
    void settle(List<UiValue> v) {
        state = State.valueOf(Wire.text(v.get(1)));
        result = state == State.SUCCEEDED ? v.get(2) : null;
        error = state == State.PENDING || state == State.SUCCEEDED ? null : Wire.text(v.get(3));
        if (!isPending()) {
            List<Consumer<ActionCall>> run = List.copyOf(callbacks);
            callbacks.clear();
            run.forEach(this::run);
        }
    }

    public State state() {
        return state;
    }

    public boolean isPending() {
        return state == State.PENDING;
    }

    /** Null unless it succeeded. */
    public UiValue result() {
        return result;
    }

    /** Why it did not succeed; null when it did, or has not ended. */
    public String error() {
        return error;
    }

    /** Runs {@code callback} when it settles; now, when it already has. */
    public ActionCall whenSettled(Consumer<ActionCall> callback) {
        if (isPending()) {
            callbacks.add(callback);
        } else {
            run(callback);
        }
        return this;
    }

    private void run(Consumer<ActionCall> callback) {
        try {
            callback.accept(this);
        } catch (RuntimeException e) {
            scope.callbackFailed(e);
        }
    }

    public void cancel() {
        if (isPending()) {
            scope.call("cancel_call", UiValue.of(id));
        }
    }
}
