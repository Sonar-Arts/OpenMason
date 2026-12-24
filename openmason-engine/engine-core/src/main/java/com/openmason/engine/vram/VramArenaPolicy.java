package com.openmason.engine.vram;

/**
 * How one GPU arena sizes, grows and shrinks. Sizes are bytes; the consumer converts to its own elements. The engine's
 * pools come from {@link VramPolicy}.
 *
 * @param vertexInitialBytes first vertex allocation
 * @param indexInitialBytes  first index allocation
 * @param growthFactor       a full arena multiplies its capacity by this
 * @param growthReserve      share of slack kept over what is needed when growing (0.25 = 25%)
 * @param alignElements      element alignment of grown capacities (a power of two)
 * @param trimFraction       shrink when live bytes fall under this share of capacity; 0 = never
 * @param sparseGrowth       reserve address space and commit pages (ARB_sparse_buffer) where the driver can: growing
 *                           then copies nothing and shrinking only gives pages back
 */
public record VramArenaPolicy(long vertexInitialBytes, long indexInitialBytes,
                              double growthFactor, double growthReserve, int alignElements,
                              double trimFraction, boolean sparseGrowth) {

    public VramArenaPolicy {
        if (vertexInitialBytes < 1 || indexInitialBytes < 1) {
            throw new IllegalArgumentException("arena sizes must be positive");
        }
        if (growthFactor <= 1.0 || growthReserve < 0
                || alignElements < 1 || Integer.bitCount(alignElements) != 1) {
            throw new IllegalArgumentException("invalid arena growth policy");
        }
        if (trimFraction < 0 || trimFraction > 0.9) {
            throw new IllegalArgumentException("trim fraction must be within [0, 0.9]");
        }
    }
}
