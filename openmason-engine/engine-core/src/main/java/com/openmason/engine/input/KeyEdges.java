package com.openmason.engine.input;

import com.openmason.engine.abi.InputAbi;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;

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

    final MemorySegment keys;
    private final KeyMask mask;

    /** @param held a byte per key, 1 while it is held (a window's {@code keys()}); read at every question */
    public KeyEdges(MemorySegment held, KeyMask mask) {
        MasonInput.API.require();
        this.mask = mask;
        MemorySegment ask = InputAbi.mip_key_mask.pointer(this::masks, Arena.global());
        keys = InputAbi.mip_keys_create(held, ask, MemorySegment.NULL);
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
        return InputAbi.mip_key_pressed(keys, key) != 0;
    }

    public boolean isDown(int key) {
        return InputAbi.mip_key_down(keys, key) != 0;
    }
}
