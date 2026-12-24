package com.openmason.engine.replication;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;

import static com.openmason.engine.replication.MasonReplication.check;
import static com.openmason.engine.replication.MasonReplication.rethrow;

/**
 * Plays one entity's network snapshots back as smooth motion ({@code mrp_interp_*}, OpenMason #135): each as a segment of
 * one expected period, bursts evenly from a queue, and a short overshoot that eases back when none comes. Positions are
 * world units, yaw and pitch degrees, times {@link System#nanoTime()} readings. One thread at a time.
 */
public final class Interpolator {

    /**
     * @param periodNanos  time between two snapshots
     * @param overshoot    how far the motion runs on past the last one, 0..1 of a period
     * @param catchUp      from this many waiting snapshots on, segments play in half the time
     * @param snapDistance an absolute pose further than this from the copy is a jump and does not slide
     */
    public record Settings(long periodNanos, float overshoot, int catchUp, double snapDistance) {
    }

    /** Holds the native state, so an interpolator is plain garbage when it is dropped. */
    private final MemorySegment state;
    private final double[] out = new double[5];
    private final MemorySegment outSegment = MemorySegment.ofArray(out);

    public Interpolator(Settings settings) {
        MasonReplication.require();
        try (Arena arena = Arena.ofConfined()) {
            state = MemorySegment.ofArray(new long[((int) MasonReplication.INTERP_SIZE.invokeExact() + 7) / 8]);
            MemorySegment config = arena.allocate(24, 8);
            config.set(MasonReplication.I64, 0, settings.periodNanos());
            config.set(MasonReplication.F32, 8, settings.overshoot());
            config.set(MasonReplication.I32, 12, settings.catchUp());
            config.set(MasonReplication.F64, 16, settings.snapDistance());
            check((int) MasonReplication.INTERP_INIT.invokeExact(state, config));
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /** Starts over at rest here. */
    public void seed(double x, double y, double z, float yaw, float pitch, long now) {
        try {
            check((int) MasonReplication.INTERP_SEED.invokeExact(state, x, y, z, yaw, pitch, now));
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /**
     * The next snapshot.
     *
     * @param pitch    NaN keeps the last one
     * @param shownX   where the copy is displayed now, with {@code shownY}, {@code shownZ}, {@code shownYaw}
     * @param absolute whether it may be a jump
     * @return true when it is one: the copy belongs there at once
     */
    public boolean receive(double x, double y, double z, float yaw, float pitch, double shownX, double shownY,
                           double shownZ, float shownYaw, boolean absolute, long now) {
        try {
            return check((int) MasonReplication.INTERP_RECEIVE.invokeExact(state, x, y, z, yaw, pitch, shownX, shownY,
                shownZ, shownYaw, absolute ? 1 : 0, now)) == 1;
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /** Works out where the copy is at {@code now}, for {@link #x} and the others; false before the first snapshot. */
    public boolean sample(long now) {
        try {
            return check((int) MasonReplication.INTERP_SAMPLE.invokeExact(state, now, outSegment)) == 1;
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    /** Makes {@link #x} and the others the newest snapshot received, played or not; false before the first. */
    public boolean latest() {
        try {
            return check((int) MasonReplication.INTERP_LATEST.invokeExact(state, outSegment)) == 1;
        } catch (Throwable t) {
            throw rethrow(t);
        }
    }

    public double x() {
        return out[0];
    }

    public double y() {
        return out[1];
    }

    public double z() {
        return out[2];
    }

    public float yaw() {
        return (float) out[3];
    }

    public float pitch() {
        return (float) out[4];
    }
}
