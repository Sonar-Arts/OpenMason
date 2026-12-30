package com.openmason.engine.rendering.postfx;

import com.openmason.engine.cenda.NativeApi;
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
            lens.set(ValueLayout.JAVA_INT, 0, width);
            lens.set(ValueLayout.JAVA_INT, 4, height);
            lens.set(ValueLayout.JAVA_FLOAT, 8, fovDegrees);
            lens.set(ValueLayout.JAVA_FLOAT, 12, farPlane);
            lens.set(ValueLayout.JAVA_FLOAT, 16, jitterX);
            lens.set(ValueLayout.JAVA_FLOAT, 20, jitterY);
            MasonPost.checked((int) MasonPost.PROJECTION.invokeExact(lens, lens.asSlice(24), lens.asSlice(88)));
            unjittered.setFromAddress(lens.address() + 24);
            jittered.setFromAddress(lens.address() + 88);
            return lens.get(ValueLayout.JAVA_FLOAT, 8);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }
}
