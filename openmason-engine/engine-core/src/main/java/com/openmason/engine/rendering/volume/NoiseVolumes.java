package com.openmason.engine.rendering.volume;

import com.openmason.engine.cenda.NativeApi;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.invoke.MethodHandle;

import static com.openmason.engine.rendering.volume.VolumeInputs.ADDR;
import static com.openmason.engine.rendering.volume.VolumeInputs.F32;
import static com.openmason.engine.rendering.volume.VolumeInputs.I32;
import static com.openmason.engine.rendering.volume.VolumeInputs.I64;
import static com.openmason.engine.rendering.volume.VolumeInputs.check;

/**
 * The tileable noise a medium's body is carved from ({@code mvi_noise_*}, #185), as repeating textures: Perlin-Worley
 * shape noise (3D RG8: billows, and turrets twice as large), Worley detail noise (3D R8), curl noise (2D RG16F). The same
 * bytes on every machine. GL thread only, except the generators, which need no context.
 */
public final class NoiseVolumes implements AutoCloseable {

    private static final MethodHandle SHAPE = VolumeInputs.status("mvi_noise_shape", I32, ADDR);
    private static final MethodHandle DETAIL = VolumeInputs.status("mvi_noise_detail", I32, ADDR);
    private static final MethodHandle CURL = VolumeInputs.status("mvi_noise_curl", I32, ADDR);
    private static final MethodHandle CREATE = VolumeInputs.maker("mvi_noise_create", I32, I32, I32);
    private static final MethodHandle GET = VolumeInputs.status("mvi_noise_get", ADDR, ADDR);
    private static final MethodHandle DESTROY = VolumeInputs.destroyer("mvi_noise_destroy");

    private MemorySegment noise;
    private final int shape;
    private final int detail;
    private final int curl;
    private final float detailMean;
    private final long gpuBytes;

    /** Sizes in texels a side. */
    public NoiseVolumes(int shapeSize, int detailSize, int curlSize) {
        VolumeInputs.requireGl();
        try (Arena arena = Arena.ofConfined()) {
            noise = VolumeInputs.made((MemorySegment) CREATE.invokeExact(shapeSize, detailSize, curlSize));
            MemorySegment info = arena.allocate(24, 8);
            check((int) GET.invokeExact(noise, info));
            shape = info.get(I32, 0);
            detail = info.get(I32, 4);
            curl = info.get(I32, 8);
            detailMean = info.get(F32, 12);
            gpuBytes = info.get(I64, 16);
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    /** {@code size}^3 texels of 2 bytes, x fastest. */
    public static byte[] shape(int size) {
        return generate(SHAPE, size, 2L * size * size * size).toArray(java.lang.foreign.ValueLayout.JAVA_BYTE);
    }

    /** {@code size}^3 bytes. */
    public static byte[] detail(int size) {
        return generate(DETAIL, size, (long) size * size * size).toArray(java.lang.foreign.ValueLayout.JAVA_BYTE);
    }

    /** {@code size}^2 (x, z) pairs, the longest of length 1. */
    public static float[] curl(int size) {
        return generate(CURL, size, 8L * size * size).toArray(F32);
    }

    private static MemorySegment generate(MethodHandle generator, int size, long bytes) {
        VolumeInputs.API.require();
        MemorySegment out = Arena.ofAuto().allocate(Math.max(bytes, 1), 4);
        try {
            check((int) generator.invokeExact(size, out));
            return out;
        } catch (Throwable t) {
            throw NativeApi.rethrow(t);
        }
    }

    public int shape() {
        return shape;
    }

    public int detail() {
        return detail;
    }

    public int curl() {
        return curl;
    }

    /** The detail noise's mean in [0, 1]: what a sample too far away to resolve it reads. */
    public float detailMean() {
        return detailMean;
    }

    public long gpuBytes() {
        return gpuBytes;
    }

    @Override
    public void close() {
        if (noise != null) VolumeInputs.destroy(DESTROY, noise);
        noise = null;
    }
}
