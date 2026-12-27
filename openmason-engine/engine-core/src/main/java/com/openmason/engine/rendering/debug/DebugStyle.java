package com.openmason.engine.rendering.debug;

/**
 * How a {@link DebugDraw} shape looks and how long it stays ({@code mdd_style}).
 *
 * @param r       0 .. 1, as {@code g}, {@code b} and {@code a}
 * @param width   of its lines in pixels, whatever the distance
 * @param seconds how long it stays: 0 = this frame, {@link Float#POSITIVE_INFINITY} = until {@link DebugDraw#clear}
 * @param through it shows through everything; otherwise the scene hides what is behind it
 */
public record DebugStyle(float r, float g, float b, float a, float width, float seconds, boolean through) {

    /** One pixel wide, for this frame, hidden by the scene. */
    public static DebugStyle of(float r, float g, float b, float a) {
        return new DebugStyle(r, g, b, a, 1f, 0f, false);
    }

    /** The same with another alpha. */
    public DebugStyle alpha(float alpha) {
        return new DebugStyle(r, g, b, alpha, width, seconds, through);
    }

    public DebugStyle width(float pixels) {
        return new DebugStyle(r, g, b, a, pixels, seconds, through);
    }

    public DebugStyle lasting(float time) {
        return new DebugStyle(r, g, b, a, width, time, through);
    }

    public DebugStyle seenThrough() {
        return new DebugStyle(r, g, b, a, width, seconds, true);
    }
}
