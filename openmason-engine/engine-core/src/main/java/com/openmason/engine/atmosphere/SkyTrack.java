package com.openmason.engine.atmosphere;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.util.List;

/**
 * A curve of the sky model: the Java mirror of {@code matm_track} ({@code mason/atmosphere.h}). Keys in strictly
 * increasing x (the sky model keys by the sun's elevation in degrees), each saying how it is reached from the key
 * before; outside the keys the curve holds its end values. Immutable. Evaluation is native.
 */
public final class SkyTrack {

    /** {@code sizeof(matm_track)}. */
    public static final long BYTES = 244;
    /** {@code MATM_TRACK_MAX_KEYS}. */
    public static final int MAX_KEYS = 12;

    /** How a key is reached from the one before ({@code MATM_EASE_*}). */
    public enum Ease {
        /** Straight. */
        LINEAR,
        /** Smoothstep. */
        SMOOTH,
        /** Linear in the sine of x (degrees): for what follows a body's height, not its angle. */
        LINEAR_SINE
    }

    /** One key: the value (a colour, or a scalar in {@code r}) at {@code x}. */
    public record Key(float x, float r, float g, float b, Ease ease) {
        public Key {
            if (ease == null) throw new IllegalArgumentException("ease is null");
        }
    }

    private final List<Key> keys;

    private SkyTrack(List<Key> keys) {
        this.keys = keys;
    }

    /** @throws IllegalArgumentException unless 1..{@link #MAX_KEYS} keys in strictly increasing x */
    public static SkyTrack of(Key... keys) {
        if (keys.length < 1 || keys.length > MAX_KEYS) {
            throw new IllegalArgumentException("a track has 1.." + MAX_KEYS + " keys, got " + keys.length);
        }
        for (int i = 1; i < keys.length; i++) {
            if (!(keys[i].x() > keys[i - 1].x())) throw new IllegalArgumentException("keys must increase in x");
        }
        return new SkyTrack(List.of(keys));
    }

    /** A scalar key reached straight from the one before. */
    public static Key key(float x, float value) {
        return new Key(x, value, 0f, 0f, Ease.LINEAR);
    }

    public static Key key(float x, float value, Ease ease) {
        return new Key(x, value, 0f, 0f, ease);
    }

    public static Key key(float x, float r, float g, float b, Ease ease) {
        return new Key(x, r, g, b, ease);
    }

    public List<Key> keys() {
        return keys;
    }

    /** Writes the struct into {@code out} (at least {@link #BYTES}). */
    public void writeTo(MemorySegment out) {
        out.set(ValueLayout.JAVA_INT, 0, keys.size());
        for (int i = 0; i < keys.size(); i++) {
            Key k = keys.get(i);
            long at = 4 + 20L * i;
            out.set(ValueLayout.JAVA_FLOAT, at, k.x());
            out.set(ValueLayout.JAVA_FLOAT, at + 4, k.r());
            out.set(ValueLayout.JAVA_FLOAT, at + 8, k.g());
            out.set(ValueLayout.JAVA_FLOAT, at + 12, k.b());
            out.set(ValueLayout.JAVA_INT, at + 16, k.ease().ordinal());
        }
    }

    /**
     * The curve's value at {@code x} ({@code matm_track_eval}): r, g, b.
     *
     * @throws IllegalStateException when the native library is unavailable
     */
    public float[] eval(float x) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment in = arena.allocate(BYTES, 4);
            writeTo(in);
            return MasonAtmosphere.trackEval(in, x, arena);
        }
    }
}
