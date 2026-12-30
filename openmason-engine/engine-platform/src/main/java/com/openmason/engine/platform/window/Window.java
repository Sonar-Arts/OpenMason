package com.openmason.engine.platform.window;

import com.openmason.engine.cenda.NativeApi;
import com.openmason.engine.platform.MasonPlatform;
import com.openmason.engine.platform.input.InputChain;
import org.lwjgl.opengl.GL;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.util.List;
import java.util.concurrent.CopyOnWriteArrayList;

import static com.openmason.engine.platform.MasonPlatform.ADDR;
import static com.openmason.engine.platform.MasonPlatform.F64;
import static com.openmason.engine.platform.MasonPlatform.I32;

/**
 * A window with its GL context: the binding of {@code mpl_window} ({@code mason/platform.h}).
 *
 * <p>Sizes are framebuffer pixels unless they say otherwise. A cursor is in the desktop's units, which on Wayland and scaled displays are others;
 * {@link #toUiX} and {@link #toUiY} make pixels of it.
 *
 * <p>Construct, register listeners, {@link #create()}, use, {@link #destroy()}. Main thread only.
 */
public final class Window {

    /** Told of a new size, in pixels for {@link #addResizeListener} and in the desktop's units for {@link #addWindowSizeListener}. */
    @FunctionalInterface
    public interface SizeListener {
        void onResized(int width, int height);
    }

    /** mpl_window_state */
    private static final long WIDTH = 0, HEIGHT = 4, SCALE_X = 16, SCALE_Y = 24, CURSOR_X = 32, CURSOR_Y = 40, REFRESH_HZ = 48, KEYS = 56, STATE_BYTES = 408;
    private static final int KEY_COUNT = 352;
    /** mpl_event */
    private static final long TYPE = 8, A = 12, B = 16, C = 20, D = 24, X = 32, Y = 40, EVENT_BYTES = 48;
    private static final int EVENT_KEY = 1, EVENT_CHARACTER = 2, EVENT_BUTTON = 3, EVENT_CURSOR = 4, EVENT_SCROLL = 5, EVENT_FOCUS = 6, EVENT_PIXELS = 7, EVENT_SIZE = 8,
        EVENT_CLOSE = 9;

    private static final MemorySegment EVENT = Arena.global().allocate(EVENT_BYTES, 8);
    private static final List<Window> OPEN = new CopyOnWriteArrayList<>();

    private final WindowSpec spec;
    private final InputChain input = new InputChain();
    private final List<SizeListener> resizeListeners = new CopyOnWriteArrayList<>();
    private final List<SizeListener> sizeListeners = new CopyOnWriteArrayList<>();
    private MemorySegment window = MemorySegment.NULL;
    private MemorySegment state;
    private Runnable closeHandler;

    public Window(WindowSpec spec) {
        this.spec = spec;
    }

    /** Creates the window with its context current on this thread, shows it, and tells the resize listeners its size. */
    public void create() {
        if (isOpen()) throw new IllegalStateException("window already created");
        MemorySegment w = spec.create();
        if (w.equals(MemorySegment.NULL)) throw new IllegalStateException("No window: " + MasonPlatform.lastError());
        window = w;
        OPEN.add(this);
        try {
            state = ((MemorySegment) MasonPlatform.WINDOW_STATE.invokeExact(w)).reinterpret(STATE_BYTES);
            MasonPlatform.WINDOW_ASK_TO_CLOSE.invokeExact(w, closeHandler != null ? 1 : 0);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
        GL.createCapabilities();
        tellSize();
    }

    /** Closes the window with its context; again does nothing. */
    public void destroy() {
        if (!isOpen()) return;
        OPEN.remove(this);
        try {
            MasonPlatform.WINDOW_DESTROY.invokeExact(window);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
        window = MemorySegment.NULL;
        state = null;
    }

    public boolean isOpen() {
        return !window.equals(MemorySegment.NULL);
    }

    /** {@code mpl_window*}, for the engine's other bindings; NULL while it is not open. */
    public MemorySegment address() {
        return window;
    }

    public InputChain input() {
        return input;
    }

    public void addResizeListener(SizeListener listener) {
        resizeListeners.add(listener);
    }

    public void addWindowSizeListener(SizeListener listener) {
        sizeListeners.add(listener);
    }

    /** What its close button does, instead of ending the frame loop. Set before {@link #create()}. */
    public void setCloseHandler(Runnable handler) {
        closeHandler = handler;
    }

    // ── what it is like, as of the event that is being handled ───────────────

    public int width() {
        return isOpen() ? state.get(I32, WIDTH) : 0;
    }

    public int height() {
        return isOpen() ? state.get(I32, HEIGHT) : 0;
    }

    /** The rate of the monitor it is on. */
    public int monitorRefreshHz() {
        return isOpen() ? state.get(I32, REFRESH_HZ) : 0;
    }

    /** A byte per key ({@link com.openmason.engine.input.InputCodes}), 1 while it is held. */
    public MemorySegment keys() {
        return state.asSlice(KEYS, KEY_COUNT);
    }

    public double toUiX(double x) {
        return x * state.get(F64, SCALE_X);
    }

    public double toUiY(double y) {
        return y * state.get(F64, SCALE_Y);
    }

    /** Where the cursor is, in pixels. */
    public double cursorUiX() {
        return toUiX(state.get(F64, CURSOR_X));
    }

    public double cursorUiY() {
        return toUiY(state.get(F64, CURSOR_Y));
    }

    // ── size ─────────────────────────────────────────────────────────────────

    /** Its size in the desktop's units, as {width, height}. */
    public int[] windowSize() {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment size = arena.allocate(8, 4);
            MasonPlatform.WINDOW_SIZE.invokeExact(window, size, size.asSlice(4));
            return size.toArray(I32);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** Asks for another size, in the desktop's units, which it may not get; follow with {@link #syncFramebufferSize()}. */
    public void setWindowSize(int width, int height) {
        try {
            MasonPlatform.WINDOW_RESIZE.invokeExact(window, width, height);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** Reads the size it really has and tells the listeners. */
    public void syncFramebufferSize() {
        try {
            MasonPlatform.WINDOW_SYNC.invokeExact(window);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
        tellSize();
    }

    private void tellSize() {
        for (SizeListener l : resizeListeners) l.onResized(width(), height());
    }

    // ── context and closing ──────────────────────────────────────────────────

    /** Ends the frame loop at its next frame. */
    public void requestClose() {
        if (!isOpen()) return;
        try {
            MasonPlatform.WINDOW_CLOSE.invokeExact(window, 1);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    public void setSwapInterval(int interval) {
        try {
            MasonPlatform.WINDOW_SWAP_INTERVAL.invokeExact(window, interval);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** Whether this window's context is current on this thread. */
    public boolean isContextCurrent() {
        try {
            return isOpen() && (int) MasonPlatform.WINDOW_IS_CURRENT.invokeExact(window) != 0;
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    public void makeContextCurrent() {
        try {
            MasonPlatform.WINDOW_MAKE_CURRENT.invokeExact(window);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    // ── events ───────────────────────────────────────────────────────────────

    /** Takes what happened since the last time, in all windows, and hands it to their listeners in its order. */
    public static void pollEvents() {
        try {
            MasonPlatform.POLL.invokeExact();
            while ((int) MasonPlatform.NEXT.invokeExact(EVENT) != 0) {
                MemorySegment w = EVENT.get(ADDR, 0);
                for (Window each : OPEN) {
                    if (each.window.equals(w)) each.dispatch(EVENT.get(I32, TYPE), EVENT.get(I32, A), EVENT.get(I32, B), EVENT.get(I32, C), EVENT.get(I32, D), EVENT.get(F64, X), EVENT.get(F64, Y));
                }
            }
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    private void dispatch(int type, int a, int b, int c, int d, double x, double y) {
        switch (type) {
            case EVENT_KEY -> input.forEach(l -> l.key(a, b, c, d));
            case EVENT_CHARACTER -> input.forEach(l -> l.character(a));
            case EVENT_BUTTON -> input.forEach(l -> l.mouseButton(a, b, c));
            case EVENT_CURSOR -> input.forEach(l -> l.cursor(x, y));
            case EVENT_SCROLL -> input.forEach(l -> l.scroll(x, y));
            case EVENT_FOCUS -> input.forEach(l -> l.focus(a != 0));
            case EVENT_PIXELS -> tellSize();
            case EVENT_SIZE -> sizeListeners.forEach(l -> l.onResized(a, b));
            case EVENT_CLOSE -> {
                if (closeHandler != null) closeHandler.run();
            }
            default -> { }
        }
    }

    /** {@code key} by the label it has on this keyboard: Ctrl+Z on a German one is the key that says Z. */
    public static int layoutKey(int key, int scancode) {
        try {
            return (int) MasonPlatform.LAYOUT_KEY.invokeExact(key, scancode);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }
}
