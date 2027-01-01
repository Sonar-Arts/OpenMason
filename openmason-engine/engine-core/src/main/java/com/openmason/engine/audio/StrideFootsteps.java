package com.openmason.engine.audio;

import com.openmason.engine.abi.SoundAbi;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;

/**
 * A walker's footsteps: one for each stride of ground covered ({@code msnd_stride}, rules in {@code mason/sound.h}). The
 * host says what "grounded" and "swimming" mean and which sample a step plays. One instance per walker, one thread.
 */
public final class StrideFootsteps {

    private final MemorySegment state;
    private final float strideLength;

    /** @param strideLength travel between footsteps */
    public StrideFootsteps(float strideLength) {
        this.strideLength = strideLength;
        this.state = MasonSound.isAvailable() ? Arena.ofAuto().allocate(MasonSound.STRIDE_BYTES, 8) : null;
        reset();
    }

    /** The stride of a body this long. */
    public static float strideFor(float bodyLength) {
        if (!MasonSound.isAvailable()) return bodyLength;
        return SoundAbi.msnd_stride_length(bodyLength);
    }

    /** How loud a body this tall steps. */
    public static float volumeFor(float standingHeight) {
        if (!MasonSound.isAvailable()) return 0;
        return SoundAbi.msnd_stride_volume(standingHeight);
    }

    /** Moves the walker to ({@code x}, {@code z}); call once per update. Returns whether a footstep fell. */
    public boolean update(float x, float z, boolean grounded, boolean swimming) {
        if (state == null) return false;
        return SoundAbi.msnd_stride_update(state, x, z, grounded ? 1 : 0, swimming ? 1 : 0) == 1;
    }

    /** Forgets position and progress; call on spawn or teleport. */
    public void reset() {
        if (state == null) return;
        SoundAbi.msnd_stride_init(state, strideLength);
    }
}
