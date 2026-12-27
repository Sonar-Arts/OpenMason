package com.openmason.engine.ui.runtime.input;

import com.openmason.engine.format.omui.UiValue;
import com.openmason.engine.ui.masonry.MKeys;
import com.openmason.engine.ui.runtime.UiDocumentInstance;
import com.openmason.engine.ui.runtime.UiElement;
import com.openmason.engine.ui.runtime.Wire;

import java.util.LinkedHashMap;
import java.util.Map;
import java.util.Objects;
import java.util.function.Consumer;

/**
 * Raw input for one document, in viewport device pixels and GLFW codes. Every call answers whether the UI took it; then
 * it must not reach the game or the editor too (docs/ui-program/ui-input.md).
 */
public final class UiInputRouter {

    private final UiDocumentInstance ui;
    private final FocusManager focus;
    private final TooltipController tooltips;
    private final DragDropController drag;
    private InputSettings settings;
    private UiActionMap actionMap;

    public UiInputRouter(UiDocumentInstance ui) {
        this(ui, InputSettings.DEFAULTS, UiActionMap.defaults());
    }

    public UiInputRouter(UiDocumentInstance ui, InputSettings settings, UiActionMap actionMap) {
        this.ui = Objects.requireNonNull(ui, "ui");
        focus = new FocusManager(ui);
        tooltips = new TooltipController(ui);
        drag = new DragDropController(ui);
        setSettings(settings);
        setActionMap(actionMap);
    }

    public UiDocumentInstance instance() {
        return ui;
    }

    public FocusManager focus() {
        return focus;
    }

    public TooltipController tooltips() {
        return tooltips;
    }

    public DragDropController drag() {
        return drag;
    }

    public InputSettings settings() {
        return settings;
    }

    public void setSettings(InputSettings s) {
        settings = Objects.requireNonNull(s, "settings");
        ui.call("input_settings", UiValue.of(s.doubleClickTime()), UiValue.of(s.doubleClickDistance()),
            UiValue.of(s.dragThreshold()), UiValue.of(s.wheelStep()), UiValue.of(s.tooltipDelay()),
            UiValue.of(s.controllerRepeatDelay()), UiValue.of(s.controllerRepeatInterval()),
            UiValue.of(s.caretBlinkInterval()));
    }

    public UiActionMap actionMap() {
        return actionMap;
    }

    /** The player's bindings of keys and controller buttons. */
    public void setActionMap(UiActionMap map) {
        actionMap = Objects.requireNonNull(map, "map");
        Map<String, UiValue> wire = new LinkedHashMap<>();
        map.toWire().forEach((action, bindings) -> wire.put(action, Wire.texts(bindings)));
        ui.call("action_map", new UiValue.Obj(wire));
    }

    // ── a frame ─────────────────────────────────────────────────────────────

    /** Moves the input clock: tooltips, key repeat of a controller, the caret. */
    public void tick(double dt) {
        ui.call("input_tick", UiValue.of(dt));
    }

    /** Follows the tree after an update; {@code UiDocumentView.layout} does it. */
    public void sync() {
        ui.call("input_sync");
    }

    // ── pointer ─────────────────────────────────────────────────────────────

    public boolean pointerMove(float x, float y) {
        return took("pointer_move", UiValue.of(x), UiValue.of(y));
    }

    public void pointerLeave() {
        ui.call("pointer_leave");
    }

    public boolean pointerDown(float x, float y, int button, int mods) {
        return took("pointer_down", UiValue.of(x), UiValue.of(y), UiValue.of(button), UiValue.of(mods));
    }

    public boolean pointerUp(float x, float y, int button, int mods) {
        return took("pointer_up", UiValue.of(x), UiValue.of(y), UiValue.of(button), UiValue.of(mods));
    }

    public boolean wheel(float x, float y, float dx, float dy, int mods) {
        return took("wheel", UiValue.of(x), UiValue.of(y), UiValue.of(dx), UiValue.of(dy), UiValue.of(mods));
    }

    // ── keys and text ───────────────────────────────────────────────────────

    /** A GLFW key callback. */
    public boolean key(int key, int action, int mods) {
        return action == MKeys.RELEASE ? keyUp(key, mods) : keyDown(key, mods, action == MKeys.REPEAT);
    }

    public boolean keyDown(int key, int mods, boolean repeat) {
        return took("key_down", UiValue.of(key), UiValue.of(mods), UiValue.of(repeat));
    }

    public boolean keyUp(int key, int mods) {
        return took("key_up", UiValue.of(key), UiValue.of(mods));
    }

    public boolean text(int codePoint) {
        return took("type", UiValue.of(codePoint));
    }

    public boolean text(String s) {
        return s != null && took("type", UiValue.of(s));
    }

    public boolean composition(CompositionEvent.Phase phase, String text, int cursor) {
        return took("compose", UiValue.of(phase.ordinal()), UiValue.of(text == null ? "" : text), UiValue.of(cursor));
    }

    public boolean gamepadButton(int button, boolean down) {
        return took("gamepad", UiValue.of(button), UiValue.of(down));
    }

    private boolean took(String op, UiValue... args) {
        return Wire.flag(ui.call(op, args));
    }

    // ── state ───────────────────────────────────────────────────────────────

    private UiValue state(String field) {
        return Wire.get(ui.call("input_state"), field);
    }

    /** Seconds of the input clock; only {@link #tick} moves it. */
    public double time() {
        return Wire.number(state("time"));
    }

    /** NaN when the pointer is not over the document. */
    public float pointerX() {
        return Wire.real(state("x"));
    }

    public float pointerY() {
        return Wire.real(state("y"));
    }

    /** Decides which glyphs {@code actionHints} show. */
    public InputDevice lastDevice() {
        return Wire.constant(InputDevice.class, state("device"));
    }

    /** What the last {@link #pointerUp} or submit clicked; null for nothing. */
    public UiElement lastClick() {
        return ui.element(state("clicked"));
    }

    public UiElement pointerCapture() {
        return ui.element(state("captured"));
    }

    /** All pointer input goes to {@code el} until the primary button is released. */
    public boolean capturePointer(UiElement el) {
        return took("capture_pointer", el.handle());
    }

    /** The editor of a {@code TextField}; null for other elements. */
    public TextFieldController textField(UiElement el) {
        return el != null && "TextField".equals(el.type()) && !el.isRemoved() ? new TextFieldController(el) : null;
    }

    // ── popups, drags and cancelling ────────────────────────────────────────

    public DragSession startDrag(UiElement source, UiValue payload, InputDevice device) {
        return drag.start(source, payload, device);
    }

    public void openPopup(UiElement popup, UiElement anchor, Consumer<DismissReason> onDismiss) {
        focus.openPopup(popup, anchor, onDismiss);
    }

    /** Shows a declared popup again that was dismissed, or that its style hides. */
    public void showPopup(UiElement popup) {
        ui.call("show_popup", popup.handle());
    }

    public void cancelInteractions(CancelReason reason) {
        ui.call("cancel_interactions", Wire.word(reason, '_'));
    }

    public void windowFocusLost() {
        cancelInteractions(CancelReason.WINDOW_FOCUS_LOST);
    }

    public void screenClosed() {
        cancelInteractions(CancelReason.SCREEN_CLOSED);
    }
}
