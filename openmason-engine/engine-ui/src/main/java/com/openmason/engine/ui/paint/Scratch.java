package com.openmason.engine.ui.paint;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.nio.charset.StandardCharsets;

/** A thread's reusable native memory for the arguments of one call, so drawing allocates nothing. */
final class Scratch {

    private static final ThreadLocal<Scratch> LOCAL = ThreadLocal.withInitial(Scratch::new);

    final MemorySegment paint = Arena.ofAuto().allocate(Paint.BYTES, 8);
    final MemorySegment floats = Arena.ofAuto().allocate(Mp.F32, 16);
    MemorySegment text = Arena.ofAuto().allocate(256);

    static Scratch get() {
        return LOCAL.get();
    }

    MemorySegment paint(Paint p) {
        return p == null ? MemorySegment.NULL : p.write(paint);
    }

    /** Four floats at float offset {@code at}. */
    MemorySegment four(int at, float a, float b, float c, float d) {
        floats.setAtIndex(Mp.F32, at, a);
        floats.setAtIndex(Mp.F32, at + 1, b);
        floats.setAtIndex(Mp.F32, at + 2, c);
        floats.setAtIndex(Mp.F32, at + 3, d);
        return at == 0 ? floats : floats.asSlice(at * 4L);
    }

    /** Writes {@code s} as UTF-8 into {@link #text} and returns its length in bytes. */
    int text(String s) {
        return text(0, s);
    }

    /** {@link #text(String)} from byte {@code at} on, behind what was written before. */
    int text(int at, String s) {
        int n = s.length();
        ensure(at, n);
        for (int i = 0; i < n; i++) {
            char c = s.charAt(i);
            if (c >= 0x80) {
                byte[] utf8 = s.getBytes(StandardCharsets.UTF_8);
                ensure(at, utf8.length);
                MemorySegment.copy(utf8, 0, text, Mp.I8, at, utf8.length);
                return utf8.length;
            }
            text.set(Mp.I8, at + i, (byte) c);
        }
        return n;
    }

    private void ensure(int kept, int more) {
        if (text.byteSize() < kept + more) {
            MemorySegment larger = Arena.ofAuto().allocate(Math.max(kept + more, text.byteSize() * 2));
            MemorySegment.copy(text, 0, larger, 0, kept);
            text = larger;
        }
    }
}
