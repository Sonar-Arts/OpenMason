package com.openmason.engine.platform.window;

import com.openmason.engine.platform.MasonPlatform;
import com.openmason.engine.platform.abi.PlatformAbi;
import com.openmason.engine.platform.abi.PlatformAbi.mpl_event;
import com.openmason.engine.platform.abi.PlatformAbi.mpl_window_state;
import com.openmason.engine.platform.input.InputChain;
import org.lwjgl.opengl.GL;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.util.List;
import java.util.concurrent.CopyOnWriteArrayList;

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
    private static final long STATE_BYTES = mpl_window_state.BYTES;

    /** mpl_event */
    private static final long EVENT_BYTES = mpl_event.BYTES;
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
        state = PlatformAbi.mpl_window_get_state(w).reinterpret(STATE_BYTES);
        PlatformAbi.mpl_window_ask_to_close(w, closeHandler != null ? 1 : 0);
        GL.createCapabilities();
        tellSize();
    }

    /** Closes the window with its context; again does nothing. */
    public void destroy() {
        if (!isOpen()) return;
        OPEN.remove(this);
        PlatformAbi.mpl_window_destroy(window);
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
        return isOpen() ? mpl_window_state.get_width(state) : 0;
    }

    public int height() {
        return isOpen() ? mpl_window_state.get_height(state) : 0;
    }

    /** The rate of the monitor it is on. */
    public int monitorRefreshHz() {
        return isOpen() ? mpl_window_state.get_refresh_hz(state) : 0;
    }

    /** A byte per key ({@link com.openmason.engine.input.InputCodes}), 1 while it is held. */
    public MemorySegment keys() {
        return state.asSlice(mpl_window_state.keys, mpl_window_state.BYTES - mpl_window_state.keys);
    }

    public double toUiX(double x) {
        return x * mpl_window_state.get_scale_x(state);
    }

    public double toUiY(double y) {
        return y * mpl_window_state.get_scale_y(state);
    }

    /** Where the cursor is, in pixels. */
    public double cursorUiX() {
        return toUiX(mpl_window_state.get_cursor_x(state));
    }

    public double cursorUiY() {
        return toUiY(mpl_window_state.get_cursor_y(state));
    }

    // ── size ─────────────────────────────────────────────────────────────────

    /** Its size in the desktop's units, as {width, height}. */
    public int[] windowSize() {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment size = arena.allocate(8, 4);
            PlatformAbi.mpl_window_size(window, size, size.asSlice(4));
            return size.toArray(I32);
        }
    }

    /** Asks for another size, in the desktop's units, which it may not get; follow with {@link #syncFramebufferSize()}. */
    public void setWindowSize(int width, int height) {
        PlatformAbi.mpl_window_resize(window, width, height);
    }

    /** Reads the size it really has and tells the listeners. */
    public void syncFramebufferSize() {
        PlatformAbi.mpl_window_sync(window);
        tellSize();
    }

    private void tellSize() {
        for (SizeListener l : resizeListeners) l.onResized(width(), height());
    }

    // ── context and closing ──────────────────────────────────────────────────

    /** Ends the frame loop at its next frame. */
    public void requestClose() {
        if (!isOpen()) return;
        PlatformAbi.mpl_window_close(window, 1);
    }

    public void setSwapInterval(int interval) {
        PlatformAbi.mpl_window_swap_interval(window, interval);
    }

    /** Whether this window's context is current on this thread. */
    public boolean isContextCurrent() {
        return isOpen() && PlatformAbi.mpl_window_is_current(window) != 0;
    }

    public void makeContextCurrent() {
        PlatformAbi.mpl_window_make_current(window);
    }

    // ── events ───────────────────────────────────────────────────────────────

    /** Takes what happened since the last time, in all windows, and hands it to their listeners in its order. */
    public static void pollEvents() {
        PlatformAbi.mpl_poll();
        while (PlatformAbi.mpl_next(EVENT) != 0) {
            MemorySegment w = mpl_event.get_window(EVENT);
            for (Window each : OPEN) {
                if (each.window.equals(w)) each.dispatch(mpl_event.get_type(EVENT), mpl_event.get_a(EVENT), mpl_event.get_b(EVENT), mpl_event.get_c(EVENT), mpl_event.get_d(EVENT), mpl_event.get_x(EVENT), mpl_event.get_y(EVENT));
            }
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
        return PlatformAbi.mpl_layout_key(key, scancode);
    }
}
