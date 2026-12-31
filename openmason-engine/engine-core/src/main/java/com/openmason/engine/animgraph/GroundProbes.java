package com.openmason.engine.animgraph;

import com.openmason.engine.abi.RigAbi.cr_ground_hit;
import com.openmason.engine.abi.RigAbi.cr_ground_probe;

import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.util.Objects;

/**
 * The probes of one ground query and the hits the host writes back: a view over the native
 * {@code cr_ground_probe} / {@code cr_ground_hit} arrays (rig.h), valid only inside
 * {@link GroundQuery#query}. Reading and writing allocate nothing.
 *
 * <p>A probe is the segment {@code origin + t * direction}, {@code t} in {@code [0, maxDistance]}, in world space;
 * {@code direction} is unit length (straight down the character's up axis).
 */
public final class GroundProbes {

    /** Every address: probes are read by raw address so an upcall allocates no segment. */
    private static final MemorySegment ALL = MemorySegment.NULL.reinterpret(Long.MAX_VALUE);
    private static final ValueLayout.OfDouble F64 = ValueLayout.JAVA_DOUBLE;
    private static final long PROBE_BYTES = cr_ground_probe.BYTES;
    private static final long HIT_BYTES = cr_ground_hit.BYTES;

    private long probes;
    private long hits;
    private int count;

    GroundProbes() {
    }

    void bind(long probesAddress, long hitsAddress, int probeCount) {
        probes = probesAddress;
        hits = hitsAddress;
        count = probeCount;
    }

    public int count() {
        return count;
    }

    private long probe(int i) {
        return probes + Objects.checkIndex(i, count) * PROBE_BYTES;
    }

    private long hit(int i) {
        return hits + Objects.checkIndex(i, count) * HIT_BYTES;
    }

    public double originX(int i) {
        return cr_ground_probe.get_origin(ALL, probe(i), 0);
    }

    public double originY(int i) {
        return cr_ground_probe.get_origin(ALL, probe(i), 1);
    }

    public double originZ(int i) {
        return cr_ground_probe.get_origin(ALL, probe(i), 2);
    }

    public double directionX(int i) {
        return cr_ground_probe.get_direction(ALL, probe(i), 0);
    }

    public double directionY(int i) {
        return cr_ground_probe.get_direction(ALL, probe(i), 1);
    }

    public double directionZ(int i) {
        return cr_ground_probe.get_direction(ALL, probe(i), 2);
    }

    public double maxDistance(int i) {
        return cr_ground_probe.get_max_distance(ALL, probe(i));
    }

    /** The leg the probe belongs to (the modifier's leg order). */
    public int foot(int i) {
        return cr_ground_probe.get_foot(ALL, probe(i));
    }

    /** 0 = heel (the ankle), 1 = toe. */
    public int point(int i) {
        return cr_ground_probe.get_point(ALL, probe(i));
    }

    /** Probe {@code i} met the ground at (x, y, z) with that surface normal (need not be unit; zero = up). */
    public void hit(int i, double x, double y, double z, float nx, float ny, float nz, int surface) {
        long h = hit(i);
        cr_ground_hit.set_hit(ALL, h, 1);
        cr_ground_hit.set_surface(ALL, h, surface);
        cr_ground_hit.set_point(ALL, h, 0, x);
        cr_ground_hit.set_point(ALL, h, 1, y);
        cr_ground_hit.set_point(ALL, h, 2, z);
        cr_ground_hit.set_normal(ALL, h, 0, nx);
        cr_ground_hit.set_normal(ALL, h, 1, ny);
        cr_ground_hit.set_normal(ALL, h, 2, nz);
    }

    /** Probe {@code i} met level ground at (x, y, z). */
    public void hit(int i, double x, double y, double z) {
        hit(i, x, y, z, 0f, 0f, 0f, 0);
    }

    /** Probe {@code i} met no ground (the default). */
    public void miss(int i) {
        cr_ground_hit.set_hit(ALL, hit(i), 0);
    }
}
