package com.openmason.engine.ui.runtime.input;


import com.openmason.engine.format.omui.UiValue;
import com.openmason.engine.ui.runtime.UiDocumentInstance;
import com.openmason.engine.ui.runtime.UiElement;
import com.openmason.engine.ui.runtime.Wire;

import java.util.Objects;

/**
 * Base of every dispatched event (#288). One object travels the whole propagation path; the
 * dispatcher sets {@link #currentTarget()} and {@link #phase()} as it goes.
 *
 * <ul>
 *   <li>{@link #stopPropagation()}: later elements on the path are skipped; the remaining
 *       handlers of the current element still run.</li>
 *   <li>{@link #stopImmediatePropagation()}: nothing else runs, not even this element's
 *       remaining handlers.</li>
 *   <li>{@link #preventDefault()}: the router skips the event's default action (moving focus,
 *       clicking the focused element, editing text, scrolling, dismissing a popup).</li>
 * </ul>
 * An event a handler stopped or prevented is <b>handled</b>: the router reports it consumed, so
 * it never also reaches gameplay or editor shortcuts.
 */
public abstract class UiEvent {

    private final UiEventType type;
    private final double time;
    private UiElement target;
    private UiElement currentTarget;
    private EventPhase phase = EventPhase.NONE;
    private boolean propagationStopped;
    private boolean immediateStopped;
    private boolean defaultPrevented;

    protected UiEvent(UiEventType type, double time) {
        this.type = Objects.requireNonNull(type, "type");
        this.time = time;
    }

    public UiEventType type() {
        return type;
    }

    /** Router clock in seconds when the event was created. */
    public double time() {
        return time;
    }

    /** The element the event is for (the hit element, the focused element, ...). */
    public UiElement target() {
        return target;
    }

    /** The element whose handlers are running now. */
    public UiElement currentTarget() {
        return currentTarget;
    }

    public EventPhase phase() {
        return phase;
    }

    public void stopPropagation() {
        propagationStopped = true;
    }

    public void stopImmediatePropagation() {
        propagationStopped = true;
        immediateStopped = true;
    }

    public void preventDefault() {
        defaultPrevented = true;
    }

    public boolean isPropagationStopped() {
        return propagationStopped;
    }

    public boolean isImmediatePropagationStopped() {
        return immediateStopped;
    }

    public boolean isDefaultPrevented() {
        return defaultPrevented;
    }

    /** Stopped or prevented by a handler: the host must treat the input as consumed. */
    public boolean isHandled() {
        return propagationStopped || defaultPrevented;
    }

    /** The event native code is dispatching, for a Java handler. */
    public static UiEvent read(UiDocumentInstance ui, UiValue v) {
        UiEventType type = Wire.constant(UiEventType.class, Wire.get(v, "type"));
        double time = Wire.number(Wire.get(v, "time"));
        float x = Wire.real(Wire.get(v, "x"));
        float y = Wire.real(Wire.get(v, "y"));
        int mods = Wire.whole(Wire.get(v, "mods"));
        String text = Wire.text(Wire.get(v, "text"));
        InputDevice device = Wire.constant(InputDevice.class, Wire.get(v, "device"));
        UiAction action = UiAction.fromId(Wire.text(Wire.get(v, "action")));
        boolean repeat = Wire.flag(Wire.get(v, "repeat"));
        UiEvent e = switch (type) {
            case POINTER_DOWN, POINTER_UP, POINTER_MOVE, POINTER_ENTER, POINTER_LEAVE, POINTER_CANCEL, CLICK ->
                new PointerEvent(type, time, x, y, Wire.real(Wire.get(v, "localX")), Wire.real(Wire.get(v, "localY")),
                    Wire.real(Wire.get(v, "scale")), Wire.whole(Wire.get(v, "button")), mods,
                    Wire.whole(Wire.get(v, "clicks")), device, Wire.whole(Wire.get(v, "buttons")));
            case WHEEL -> new WheelEvent(time, x, y, Wire.real(Wire.get(v, "dx")), Wire.real(Wire.get(v, "dy")), mods);
            case KEY_DOWN, KEY_UP -> new KeyEvent(type, time, Wire.whole(Wire.get(v, "key")), mods, repeat, action);
            case TEXT_INPUT -> new TextInputEvent(time, text);
            case COMPOSITION -> new CompositionEvent(time,
                CompositionEvent.Phase.values()[Wire.whole(Wire.get(v, "composition"))], text, Wire.whole(Wire.get(v, "cursor")));
            case NAVIGATE, SUBMIT, CANCEL -> new NavigationEvent(type, time, action, device, repeat);
            case FOCUS_IN, FOCUS_OUT, FOCUS, BLUR -> new FocusEvent(type, time, ui.element(Wire.get(v, "related")), device);
            case CHANGE, COMMIT -> new ChangeEvent(type, time, Wire.text(Wire.get(v, "previous")), text);
            case DRAG_START, DRAG_ENTER, DRAG_LEAVE, DRAG_OVER, DRAG_DROP, DRAG_END ->
                new DragEvent(type, time, x, y, DragSession.read(ui, Wire.get(v, "drag")), Wire.get(v, "payload"));
            case DISMISS -> new DismissEvent(time, Wire.constant(DismissReason.class, Wire.get(v, "reason")));
        };
        e.target = ui.element(Wire.get(v, "target"));
        e.currentTarget = ui.element(Wire.get(v, "current"));
        e.phase = Wire.constant(EventPhase.class, Wire.get(v, "phase"));
        e.propagationStopped = Wire.flag(Wire.get(v, "stopped"));
        e.defaultPrevented = Wire.flag(Wire.get(v, "prevented"));
        return e;
    }

    /** What the handler decided, for native code. {@code failed}: what it threw, or null. */
    public final UiValue outcome(String failed) {
        return Wire.object("stop", UiValue.of(propagationStopped), "stopNow", UiValue.of(immediateStopped), "prevent",
            UiValue.of(defaultPrevented), "accept", UiValue.of(accepted()), "payload", payloadToStart(), "failed",
            failed == null ? null : UiValue.of(failed));
    }

    /** A drag-over handler took the drop. */
    boolean accepted() {
        return false;
    }

    /** What a drag-start handler gave; null for nothing. */
    UiValue payloadToStart() {
        return null;
    }

    @Override
    public String toString() {
        return type + (target == null ? "" : " -> " + target.key());
    }
}
