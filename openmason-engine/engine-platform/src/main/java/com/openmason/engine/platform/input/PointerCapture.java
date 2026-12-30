package com.openmason.engine.platform.input;

import com.openmason.engine.cenda.NativeApi;
import com.openmason.engine.platform.MasonPlatform;
import com.openmason.engine.platform.window.Window;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;

import static com.openmason.engine.platform.MasonPlatform.F32;

/** A window's captured mouse and how far it looks: the binding of {@code mpl_capture} and {@code mpl_look} ({@code mason/platform.h}). */
public final class PointerCapture {

    /** Receives how far to look, up is positive. */
    @FunctionalInterface
    public interface Sink {
        void look(float dx, float dy);
    }

    private static final long LOOK_BYTES = 12;

    private final Window window;
    private final float sensitivity;
    /** mpl_look, then dx and dy */
    private final MemorySegment look = Arena.ofAuto().allocate(LOOK_BYTES + 8, 4);
    private final MemorySegment dx = look.asSlice(LOOK_BYTES, 4);
    private final MemorySegment dy = look.asSlice(LOOK_BYTES + 4, 4);
    private boolean captured;

    public PointerCapture(Window window, float sensitivity) {
        this.window = window;
        this.sensitivity = sensitivity;
    }

    public boolean isCaptured() {
        return captured;
    }

    /** Hides and holds the cursor, or lets it go; nothing happens when it already is so. */
    public void setCaptured(boolean capture) {
        if (capture == captured || !window.isOpen()) return;
        captured = capture;
        try {
            MasonPlatform.CAPTURE.invokeExact(window.address(), capture ? 1 : 0);
            MasonPlatform.LOOK_SKIP.invokeExact(look);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** Lets go of the cursor but still counts as captured: the window lost the focus. */
    public void temporaryRelease() {
        if (!window.isOpen()) return;
        try {
            MasonPlatform.CAPTURE_PAUSE.invokeExact(window.address());
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** Takes a cursor event; {@code sink} hears of it while captured and {@code lookEnabled}. */
    public void onCursor(double x, double y, boolean lookEnabled, Sink sink) {
        int moved;
        try {
            moved = (int) MasonPlatform.LOOK_MOVE.invokeExact(look, x, y, captured && lookEnabled ? 1 : 0, sensitivity, dx, dy);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
        if (moved != 0) sink.look(dx.get(F32, 0), dy.get(F32, 0));
    }
}
