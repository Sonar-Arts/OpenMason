package com.openmason.engine.platform.loop;

import com.openmason.engine.cenda.NativeApi;
import com.openmason.engine.platform.MasonPlatform;
import com.openmason.engine.platform.window.Window;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.util.function.ToLongFunction;

import static com.openmason.engine.platform.MasonPlatform.F32;

/**
 * Frames until the window should close or {@link #stop()}: the host's steps around {@code mpl_frames} ({@code mason/platform.h}), which measures and
 * paces them. In order: {@link Frame#beforePoll()}, the events, {@link Frame#update}, {@link Frame#afterUpdate()}, {@link Frame#render()},
 * {@link Frame#beforeSwap()}, the swap, the rest of the budget asleep.
 */
public final class FrameLoop {

    /** What one frame does. Main thread. */
    public interface Frame {
        default void beforePoll() {
        }

        /** @param dt seconds since the previous frame, at most the loop's maximum */
        void update(float dt);

        default void afterUpdate() {
        }

        void render();

        default void beforeSwap() {
        }
    }

    private final Window window;
    private final ToLongFunction<Window> budget;
    /** mpl_frames */
    private final MemorySegment frames = Arena.ofAuto().allocate(24, 8);
    private volatile boolean running;

    /**
     * @param maxDeltaSeconds the longest step {@link Frame#update} sees
     * @param budget          what a frame may take in nanoseconds, 0 = anything; asked once a frame
     */
    public FrameLoop(Window window, float maxDeltaSeconds, ToLongFunction<Window> budget) {
        this.window = window;
        this.budget = budget;
        frames.set(F32, 16, maxDeltaSeconds);
    }

    public void run(Frame frame) {
        running = true;
        try {
            while (running && (int) MasonPlatform.FRAME_BEGIN.invokeExact(frames, window.address()) != 0) {
                frame.beforePoll();
                Window.pollEvents();
                frame.update((float) MasonPlatform.FRAME_DELTA.invokeExact(frames));
                frame.afterUpdate();
                frame.render();
                frame.beforeSwap();
                MasonPlatform.FRAME_END.invokeExact(frames, window.address(), budget.applyAsLong(window));
            }
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
        running = false;
    }

    /** Ends the loop after the current frame. */
    public void stop() {
        running = false;
    }

    /**
     * What a frame may take, 0 = anything ({@code mpl_frame_budget}).
     *
     * @param vsync  hold it to {@code refreshHz}
     * @param maxFps 0 = no limit
     */
    public static long budgetNanos(boolean vsync, int refreshHz, int maxFps) {
        try {
            return (long) MasonPlatform.FRAME_BUDGET.invokeExact(vsync ? 1 : 0, refreshHz, maxFps);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }
}
