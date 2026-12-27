package com.openmason.engine.ui.paint;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.util.Arrays;

/** An outline of straight segments. Build one with {@link PathBuilder}. */
public final class Path extends NativeObject {

    private Path(MemorySegment address) {
        super(address);
    }

    static Path of(byte[] verbs, int verbCount, float[] points, int pointFloats) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment v = Mp.copy(arena, Arrays.copyOf(verbs, verbCount));
            MemorySegment p = arena.allocateFrom(Mp.F32, Arrays.copyOf(points, pointFloats));
            return new Path(Mp.object(
                () -> (MemorySegment) Mp.PATH_CREATE.invokeExact(v, verbCount, p, pointFloats)));
        }
    }
}
