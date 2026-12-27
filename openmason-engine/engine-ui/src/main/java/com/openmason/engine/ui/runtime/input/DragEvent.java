package com.openmason.engine.ui.runtime.input;

import com.openmason.engine.format.omui.UiValue;

/** Drag and drop: from {@code DRAG_START}, whose handler gives the payload, to {@code DRAG_END}. */
public final class DragEvent extends UiEvent {

    private final float x;
    private final float y;
    private final DragSession session;
    private UiValue payload;
    private boolean accepted;

    DragEvent(UiEventType type, double time, float x, float y, DragSession session, UiValue payload) {
        super(type, time);
        this.x = x;
        this.y = y;
        this.session = session;
        this.payload = payload;
    }

    public float x() {
        return x;
    }

    public float y() {
        return y;
    }

    /** Null in {@code DRAG_START}: there is none yet. */
    public DragSession session() {
        return session;
    }

    /** {@code DRAG_START} only: this element is dragged, carrying {@code payload}. */
    public void setPayload(UiValue payload) {
        if (type() != UiEventType.DRAG_START) {
            throw new IllegalStateException("setPayload is only valid on DRAG_START");
        }
        this.payload = payload;
        stopPropagation();
    }

    public UiValue payload() {
        return session != null ? session.payload() : payload;
    }

    /** {@code DRAG_OVER} only: the current element takes the drop. */
    public void acceptDrop() {
        if (type() != UiEventType.DRAG_OVER) {
            throw new IllegalStateException("acceptDrop is only valid on DRAG_OVER");
        }
        accepted = true;
        stopPropagation();
    }

    @Override
    boolean accepted() {
        return accepted;
    }

    @Override
    UiValue payloadToStart() {
        return type() == UiEventType.DRAG_START && !(payload instanceof UiValue.Null) ? payload : null;
    }
}
