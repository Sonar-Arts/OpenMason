package com.openmason.engine.platform.input;

import com.openmason.engine.platform.MasonPlatform;
import com.openmason.engine.platform.abi.PlatformAbi;
import com.openmason.engine.platform.abi.PlatformAbi.mpl_pads;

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
        int changed = PlatformAbi.mpl_pads_poll(pads);
        int held = mpl_pads.get_held(pads);
        for (; changed != 0; changed &= changed - 1) {
            int button = Integer.numberOfTrailingZeros(changed);
            sink.button(button, (held >>> button & 1) != 0);
        }
    }
}
