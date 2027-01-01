package com.openmason.engine.replication;

import com.openmason.engine.abi.ReplicationAbi;
import com.openmason.engine.abi.ReplicationAbi.mrp_interp_config;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;

import static com.openmason.engine.replication.MasonReplication.check;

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
            state = MemorySegment.ofArray(new long[(ReplicationAbi.mrp_interp_size() + 7) / 8]);
            MemorySegment config = arena.allocate(24, 8);
            mrp_interp_config.set_period_ns(config, settings.periodNanos());
            mrp_interp_config.set_overshoot(config, settings.overshoot());
            mrp_interp_config.set_catch_up(config, settings.catchUp());
            mrp_interp_config.set_snap_distance(config, settings.snapDistance());
            check(ReplicationAbi.mrp_interp_init(state, config));
        }
    }

    /** Starts over at rest here. */
    public void seed(double x, double y, double z, float yaw, float pitch, long now) {
        check(ReplicationAbi.mrp_interp_seed(state, x, y, z, yaw, pitch, now));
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
        return check(ReplicationAbi.mrp_interp_receive(state, x, y, z, yaw, pitch, shownX, shownY,
            shownZ, shownYaw, absolute ? 1 : 0, now)) == 1;
    }

    /** Works out where the copy is at {@code now}, for {@link #x} and the others; false before the first snapshot. */
    public boolean sample(long now) {
        return check(ReplicationAbi.mrp_interp_sample(state, now, outSegment)) == 1;
    }

    /** Makes {@link #x} and the others the newest snapshot received, played or not; false before the first. */
    public boolean latest() {
        return check(ReplicationAbi.mrp_interp_latest(state, outSegment)) == 1;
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
