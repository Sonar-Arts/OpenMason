package com.openmason.engine.platform.input;

import com.openmason.engine.cenda.NativeApi;
import com.openmason.engine.platform.MasonPlatform;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;

import static com.openmason.engine.platform.MasonPlatform.I32;

/** The buttons of all gamepads together: the binding of {@code mpl_pads} ({@code mason/platform.h}). The left stick also counts as the direction buttons. */
public final class GamepadSource {

    /** Hears of one button that went down or up. */
    @FunctionalInterface
    public interface Sink {
        void button(int button, boolean down);
    }

    private final MemorySegment pads = Arena.ofAuto().allocate(8, 4);

    /** Tells {@code sink} which buttons changed since the last poll. */
    public void poll(Sink sink) {
        if (!MasonPlatform.API.available()) return;
        int changed;
        try {
            changed = (int) MasonPlatform.PADS_POLL.invokeExact(pads);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
        int held = pads.get(I32, 0);
        for (; changed != 0; changed &= changed - 1) {
            int button = Integer.numberOfTrailingZeros(changed);
            sink.button(button, (held >>> button & 1) != 0);
        }
    }
}
