package com.openmason.engine.ui.runtime.input;

/**
 * Every event the input router dispatches (#288). Each type either bubbles (trickle-down,
 * target, bubble-up) or does not (trickle-down and target only), following Unity UI Toolkit:
 * enter/leave, focus/blur and the drag enter/leave/end notifications are per-element and do
 * not bubble; everything a parent may want to handle for its children bubbles.
 */
public enum UiEventType {
    POINTER_DOWN,
    POINTER_UP,
    POINTER_MOVE,
    /** The pointer entered this element or one of its descendants (sent to each element of the entered chain). */
    POINTER_ENTER,
    POINTER_LEAVE,
    /** A captured or pressed pointer interaction ended without a release (focus loss, removal, screen close). */
    POINTER_CANCEL,
    /** Pressed and released over the same enabled element, or submitted from the keyboard or a controller. */
    CLICK,
    WHEEL,
    KEY_DOWN,
    KEY_UP,
    TEXT_INPUT,
    COMPOSITION,
    /** A navigation action: a direction, next or previous. */
    NAVIGATE,
    SUBMIT,
    CANCEL,
    FOCUS_IN,
    FOCUS_OUT,
    FOCUS,
    BLUR,
    /** A text field's value changed while editing. */
    CHANGE,
    /** A text field's value was committed (Enter, or blur with {@code commitOnBlur}). */
    COMMIT,
    /** Sent to the drag source when a drag would start; a handler supplies the payload. */
    DRAG_START,
    DRAG_ENTER,
    DRAG_LEAVE,
    /** The dragged payload is over this element; a handler accepts it with {@link DragEvent#acceptDrop()}. */
    DRAG_OVER,
    DRAG_DROP,
    /** Sent to the drag source exactly once per drag, with the outcome. */
    DRAG_END,
    /** A popup is being dismissed; preventing the default keeps it open. */
    DISMISS
}
