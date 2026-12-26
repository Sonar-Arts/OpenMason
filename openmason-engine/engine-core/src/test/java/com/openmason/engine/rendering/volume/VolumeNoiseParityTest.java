package com.openmason.engine.rendering.volume;

import com.openmason.engine.rendering.volume.frozen.FrozenCloudNoise;
import org.junit.jupiter.api.Test;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;

import static org.junit.jupiter.api.Assertions.assertArrayEquals;
import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertThrows;

/** The native noise is the Java noise it replaced, byte for byte: clouds keep their shape. */
class VolumeNoiseParityTest {

    private static final int[] SIZES = {2, 7, 16, 32, 64};

    @Test
    void shape() {
        for (int size : SIZES) assertArrayEquals(FrozenCloudNoise.shape(size), NoiseVolumes.shape(size), "size " + size);
    }

    @Test
    void detail() {
        for (int size : SIZES) assertArrayEquals(FrozenCloudNoise.detail(size), NoiseVolumes.detail(size), "size " + size);
    }

    @Test
    void curl() {
        for (int size : new int[] {2, 9, 64, 128}) {
            assertArrayEquals(FrozenCloudNoise.curl(size), NoiseVolumes.curl(size), 0f, "size " + size);
        }
    }

    /** The digests ctest volume_inputs holds the library to on every platform are the Java noise's. */
    @Test
    void theNativeTestPinsTheJavaBytes() {
        assertEquals("00f269b1aee281d0", digest(FrozenCloudNoise.shape(32)));
        assertEquals("cdd8079257811169", digest(FrozenCloudNoise.detail(32)));
        float[] curl = FrozenCloudNoise.curl(64);
        ByteBuffer bytes = ByteBuffer.allocate(curl.length * 4).order(ByteOrder.LITTLE_ENDIAN);
        bytes.asFloatBuffer().put(curl);
        assertEquals("fbe123e45133592f", digest(bytes.array()));
    }

    private static String digest(byte[] data) {
        long h = 0xCBF29CE484222325L;
        for (byte b : data) h = (h ^ (b & 0xFF)) * 0x100000001B3L;
        return String.format("%016x", h);
    }

    @Test
    void sizesOutOfRangeAreRefused() {
        assertThrows(IllegalArgumentException.class, () -> NoiseVolumes.shape(1));
        assertThrows(IllegalArgumentException.class, () -> NoiseVolumes.detail(257));
    }
}
