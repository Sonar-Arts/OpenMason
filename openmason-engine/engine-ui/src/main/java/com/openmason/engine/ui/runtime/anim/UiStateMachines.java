package com.openmason.engine.ui.runtime.anim;

import com.openmason.engine.format.omui.UiValue;
import com.openmason.engine.ui.runtime.UiDocumentInstance;
import com.openmason.engine.ui.runtime.Wire;

/** The UI state machines of the screen (scope {@code ""}) and of its component instances (their keys). */
public record UiStateMachines(UiDocumentInstance ui) {

    /**
     * The token of the clip whose end means the state is reached; 0 when it already is.
     *
     * @throws IllegalArgumentException for an unknown machine or state
     */
    public long set(String scope, String machine, String state, UiAnimator.Listener listener) {
        return (long) Wire.number(ui.call("machine_set", UiValue.of(scope), UiValue.of(machine), UiValue.of(state),
            ui.animator().listener(listener)));
    }

    /** Null when there is no such machine. */
    public String state(String scope, String machine) {
        return Wire.text(ui.call("machine_state", UiValue.of(scope), UiValue.of(machine)));
    }
}
