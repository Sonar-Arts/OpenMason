package com.openmason.engine.input;

import com.openmason.engine.cenda.NativeApi;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;

/** Which mouse buttons are down: the binding of {@code mip_buttons} ({@code mason/input.h}). */
public final class MouseButtons {

    private static final int COUNT = 8;

    private final MemorySegment down;

    public MouseButtons() {
        MasonInput.API.require();
        down = Arena.ofAuto().allocate(COUNT);
    }

    public void onButton(int button, int action) {
        try {
            MasonInput.BUTTONS_EVENT.invokeExact(down, button, action);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    public boolean isDown(int button) {
        return button >= 0 && button < COUNT && down.get(ValueLayout.JAVA_BYTE, button) != 0;
    }

    /** None is down any more: what a menu was clicked with is not for the world behind it. */
    public void clear() {
        try {
            MasonInput.BUTTONS_CLEAR.invokeExact(down);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }
}
