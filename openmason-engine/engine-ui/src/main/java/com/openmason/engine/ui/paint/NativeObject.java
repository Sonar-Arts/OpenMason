package com.openmason.engine.ui.paint;

import com.openmason.engine.ui.abi.PaintAbi;

import java.lang.foreign.MemorySegment;
import java.lang.ref.Cleaner;

/**
 * An immutable native drawing object ({@code mp_object}): an image, typeface, font, path, shader, filter or effect.
 * Closing one that others were made from is safe, they keep what they need. One dropped without closing is freed by
 * a cleaner.
 */
public abstract class NativeObject implements AutoCloseable {

    private static final Cleaner CLEANER = Cleaner.create();

    private static final class Release implements Runnable {
        private MemorySegment address;

        Release(MemorySegment address) {
            this.address = address;
        }

        @Override
        public synchronized void run() {
            if (address != null) {
                PaintAbi.mp_object_destroy(address);
                address = null;
            }
        }
    }

    private final Release release;
    private final Cleaner.Cleanable cleanable;

    /** @param address a new object, or NULL when the constructor failed */
    NativeObject(MemorySegment address) {
        if (address.equals(MemorySegment.NULL)) {
            throw new IllegalArgumentException(Mp.lastError());
        }
        release = new Release(address);
        cleanable = CLEANER.register(this, release);
    }

    final MemorySegment address() {
        MemorySegment a = release.address;
        if (a == null) {
            throw new IllegalStateException(getClass().getSimpleName() + " is closed");
        }
        return a;
    }

    /** Names the object to other native code, for as long as it stays open. */
    public final long nativeAddress() {
        return address().address();
    }

    static MemorySegment addressOf(NativeObject o) {
        return o == null ? MemorySegment.NULL : o.address();
    }

    public final boolean isClosed() {
        return release.address == null;
    }

    @Override
    public final void close() {
        cleanable.clean();
    }
}
