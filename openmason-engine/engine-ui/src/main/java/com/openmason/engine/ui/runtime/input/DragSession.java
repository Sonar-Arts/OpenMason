package com.openmason.engine.ui.runtime.input;

import com.openmason.engine.format.omui.UiValue;
import com.openmason.engine.ui.runtime.UiDocumentInstance;
import com.openmason.engine.ui.runtime.UiElement;
import com.openmason.engine.ui.runtime.Wire;

/**
 * One drag, from pick-up to drop or cancel. The source owns the payload until the outcome is {@code DROPPED}. Reads the
 * session as it is now; the last few stay readable after their end.
 */
public record DragSession(UiDocumentInstance ui, int id) {

    public enum Outcome { IN_PROGRESS, DROPPED, CANCELLED }

    static DragSession read(UiDocumentInstance ui, UiValue v) {
        return v instanceof UiValue.Null ? null : new DragSession(ui, Wire.whole(Wire.get(v, "id")));
    }

    private UiValue get(String field) {
        return Wire.get(ui.call("drag", UiValue.of(id)), field);
    }

    public UiElement source() {
        return ui.element(get("source"));
    }

    public UiValue payload() {
        return get("payload");
    }

    public InputDevice device() {
        return Wire.constant(InputDevice.class, get("device"));
    }

    /** The element that takes the drop where the pointer is now; null for none. */
    public UiElement acceptor() {
        return ui.element(get("acceptor"));
    }

    public UiElement dropTarget() {
        return ui.element(get("dropTarget"));
    }

    public Outcome outcome() {
        return Outcome.valueOf(Wire.text(get("outcome")));
    }

    public CancelReason cancelReason() {
        return Wire.constant(CancelReason.class, get("reason"));
    }

    public boolean isLive() {
        return outcome() == Outcome.IN_PROGRESS;
    }

    /** Whether a late reply to this drag's drop still applies. */
    public boolean isCurrent() {
        return Wire.flag(get("current"));
    }
}
