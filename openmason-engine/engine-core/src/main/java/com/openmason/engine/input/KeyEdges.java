package com.openmason.engine.input;

import com.openmason.engine.cenda.NativeApi;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.lang.foreign.Arena;
import java.lang.foreign.FunctionDescriptor;
import java.lang.foreign.Linker;
import java.lang.foreign.MemorySegment;
import java.lang.invoke.MethodHandles;
import java.lang.invoke.MethodType;

import static com.openmason.engine.input.MasonInput.ADDR;
import static com.openmason.engine.input.MasonInput.I32;

/**
 * Held keys and the poll on which one goes down: the binding of {@code mip_keys} ({@code mason/input.h}). Ask for the same keys every frame. A key
 * that the {@link KeyMask} claims reads as up, and its press is spent. A window has one of these, for as long as the program runs: it is never freed.
 */
public final class KeyEdges {

    /** Keys another layer owns right now: a text field that is being typed into. */
    @FunctionalInterface
    public interface KeyMask {
        boolean masks(int key);
    }

    private static final Logger LOGGER = LoggerFactory.getLogger(KeyEdges.class);
    private static final MethodType MASK = MethodType.methodType(int.class, MemorySegment.class, int.class);

    final MemorySegment keys;
    private final KeyMask mask;

    /** @param held a byte per key, 1 while it is held (a window's {@code keys()}); read at every question */
    public KeyEdges(MemorySegment held, KeyMask mask) {
        MasonInput.API.require();
        this.mask = mask;
        try {
            MemorySegment ask = Linker.nativeLinker().upcallStub(
                MethodHandles.lookup().findVirtual(KeyEdges.class, "masks", MASK).bindTo(this), FunctionDescriptor.of(I32, ADDR, I32), Arena.global());
            keys = (MemorySegment) MasonInput.KEYS_CREATE.invokeExact(held, ask, MemorySegment.NULL);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** An exception must not pass through the native side. */
    private int masks(MemorySegment user, int key) {
        try {
            return mask.masks(key) ? 1 : 0;
        } catch (RuntimeException e) {
            LOGGER.error("Who has key {}?", key, e);
            return 0;
        }
    }

    /** True only on the poll where the key goes down. */
    public boolean pressedOnce(int key) {
        try {
            return (int) MasonInput.KEY_PRESSED.invokeExact(keys, key) != 0;
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    public boolean isDown(int key) {
        try {
            return (int) MasonInput.KEY_DOWN.invokeExact(keys, key) != 0;
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }
}
