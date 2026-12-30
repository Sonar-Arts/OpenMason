package com.openmason.engine.ui.runtime.input;

import com.openmason.engine.ui.data.UiValue;
import com.openmason.engine.ui.masonry.MKeys;
import com.openmason.engine.ui.runtime.UiDocumentInstance;
import com.openmason.engine.ui.runtime.UiElement;
import com.openmason.engine.ui.runtime.Wire;

import java.util.LinkedHashMap;
import java.util.Map;
import java.util.Objects;

/**
 * Raw input for one document, in viewport device pixels and GLFW codes. Every call answers whether the UI took it; then
 * it must not reach the game or the editor too (docs/ui-program/ui-input.md).
 */
public final class UiInputRouter {

    /** The primary mouse button. */
    public static final int PRIMARY = 0;

    private final UiDocumentInstance ui;
    private final FocusManager focus;
    private InputSettings settings;
    private UiActionMap actionMap;

    public UiInputRouter(UiDocumentInstance ui) {
        this.ui = Objects.requireNonNull(ui, "ui");
        focus = new FocusManager(ui);
        setSettings(InputSettings.DEFAULTS);
        setActionMap(UiActionMap.defaults());
    }

    public UiDocumentInstance instance() {
        return ui;
    }

    public FocusManager focus() {
        return focus;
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

    public boolean gamepadButton(int button, boolean down) {
        return took("gamepad", UiValue.of(button), UiValue.of(down));
    }

    private boolean took(String op, UiValue... args) {
        return Wire.flag(ui.call(op, args));
    }

    // ── state ───────────────────────────────────────────────────────────────

    /** What the last {@link #pointerUp} or submit clicked; null for nothing. */
    public UiElement lastClick() {
        return ui.element(Wire.get(ui.call("input_state"), "clicked"));
    }

        public void cancelInteractions(CancelReason reason) {
        ui.call("cancel_interactions", Wire.word(reason, '_'));
    }

    public void screenClosed() {
        cancelInteractions(CancelReason.SCREEN_CLOSED);
    }
}
