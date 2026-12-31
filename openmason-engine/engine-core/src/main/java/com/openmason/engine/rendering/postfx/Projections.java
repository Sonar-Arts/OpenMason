package com.openmason.engine.rendering.postfx;

import com.openmason.engine.abi.PostAbi;
import com.openmason.engine.abi.PostAbi.mpo_lens;
import org.joml.Matrix4f;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;

/** A lens's perspective projection, with and without TAA's jitter ({@code mpo_projection}). No GL. */
public final class Projections {

    /** {@code mpo_lens}, then the two matrices. */
    private static final long BYTES = 24 + 2 * 64;

    private Projections() {
    }

    /**
     * @param fovDegrees vertical, kept within what the engine allows (10 .. 120, 70 for a NaN)
     * @param jitterX    NDC ({@link PostProcessingPipeline#taaJitter})
     * @return the angle used
     */
    public static float perspective(int width, int height, float fovDegrees, float farPlane, float jitterX, float jitterY,
                                    Matrix4f unjittered, Matrix4f jittered) {
        MasonPost.API.require();
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment lens = arena.allocate(BYTES, 16);
            mpo_lens.set_width(lens, width);
            mpo_lens.set_height(lens, height);
            mpo_lens.set_fov_deg(lens, fovDegrees);
            mpo_lens.set_far_plane(lens, farPlane);
            mpo_lens.set_jitter(lens, 0, jitterX);
            mpo_lens.set_jitter(lens, 1, jitterY);
            MasonPost.checked(PostAbi.mpo_projection(lens, lens.asSlice(24), lens.asSlice(88)));
            unjittered.setFromAddress(lens.address() + 24);
            jittered.setFromAddress(lens.address() + 88);
            return mpo_lens.get_fov_deg(lens);
        }
    }
}
