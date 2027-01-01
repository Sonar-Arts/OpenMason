package com.openmason.engine.input;

import com.openmason.engine.abi.InputAbi;
import com.openmason.engine.abi.InputAbi.mip_buttons;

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
        InputAbi.mip_buttons_event(down, button, action);
    }

    public boolean isDown(int button) {
        return button >= 0 && button < COUNT && mip_buttons.get_down(down, button, 0) != 0;
    }

    /** None is down any more: what a menu was clicked with is not for the world behind it. */
    public void clear() {
        InputAbi.mip_buttons_clear(down);
    }
}
