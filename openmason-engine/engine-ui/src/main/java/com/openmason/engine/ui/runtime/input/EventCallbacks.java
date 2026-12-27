package com.openmason.engine.ui.runtime.input;

/** When a handler hears an event: on its way down from the root, or at the target and back up. */
public final class EventCallbacks {

    public enum Phase { TRICKLE_DOWN, BUBBLE_UP }

    private EventCallbacks() {
    }
}
