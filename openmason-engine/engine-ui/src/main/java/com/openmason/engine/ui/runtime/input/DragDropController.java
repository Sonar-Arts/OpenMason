package com.openmason.engine.ui.runtime.input;

import com.openmason.engine.format.omui.UiValue;
import com.openmason.engine.ui.runtime.UiDocumentInstance;
import com.openmason.engine.ui.runtime.UiElement;
import com.openmason.engine.ui.runtime.Wire;

/** The document's one live drag. */
public record DragDropController(UiDocumentInstance ui) {

    /** Null when nothing is dragged. */
    public DragSession session() {
        return DragSession.read(ui, ui.call("drag"));
    }

    public boolean active() {
        return session() != null;
    }

    /** From code: moved by focus navigation, unless {@code device} is the mouse. Ends a live drag first. */
    public DragSession start(UiElement source, UiValue payload, InputDevice device) {
        return DragSession.read(ui, ui.call("start_drag", source.handle(), payload, Wire.word(device, '_')));
    }

    public void cancel(CancelReason reason) {
        ui.call("cancel_drag", Wire.word(reason, '_'));
    }
}
