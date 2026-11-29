package com.openmason.engine.video;

import org.junit.jupiter.api.AfterEach;
import org.junit.jupiter.api.BeforeEach;
import org.junit.jupiter.api.Tag;
import org.junit.jupiter.api.Test;

import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.Arrays;
import java.util.Random;

import static org.junit.jupiter.api.Assertions.assertArrayEquals;
import static org.junit.jupiter.api.Assertions.assertDoesNotThrow;
import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertFalse;
import static org.junit.jupiter.api.Assertions.assertThrows;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/**
 * The cmv_* ABI through FFM, over the same fixture as the native suite
 * ({@code cenda/tests/video_test.cpp}): {@code cenda/tests/fixtures/video/grey12_64x48_24fps.mpg} =
 * 64x48, 24 fps, 12 frames, frame i a flat grey of level i * 20.
 */
@Tag("regression")
class CendaVideoTest {

    private static final int W = 64;
    private static final int H = 48;
    private static final int FRAMES = 12;
    private static final int TOLERANCE = 4;

    private CendaVideo.Video video;

    static Path fixture() {
        Path p = Path.of("").toAbsolutePath();
        // Surefire runs in the module directory (openmason-engine/engine-core).
        Path engine = p.getFileName().toString().equals("engine-core") ? p.getParent() : p.resolve("openmason-engine");
        return engine.resolve("cenda/tests/fixtures/video/grey12_64x48_24fps.mpg");
    }

    @BeforeEach
    void open() throws IOException {
        assumeTrue(CendaVideo.isAvailable(), () -> "Cenda video not built: " + CendaVideo.unavailableReason());
        video = CendaVideo.open(Files.readAllBytes(fixture()));
    }

    @AfterEach
    void close() {
        if (video != null) video.close();
    }

    private static boolean isFrame(byte[] rgba, int index) {
        int level = index * 20;
        for (int i = 0; i < W * H; i++) {
            for (int c = 0; c < 3; c++) {
                if (Math.abs((rgba[i * 4 + c] & 0xFF) - level) > TOLERANCE) return false;
            }
            if ((rgba[i * 4 + 3] & 0xFF) != 255) return false;
        }
        return true;
    }

    @Test
    void reportsTheClip() {
        assertEquals(W, video.width());
        assertEquals(H, video.height());
        assertEquals(24.0, video.fps(), 1e-9);
        assertEquals(FRAMES, video.frameCount());
        assertEquals(0.5, video.duration(), 1e-9);
    }

    @Test
    void decodesEveryFrameInOrder() {
        byte[] dst = new byte[W * H * 4];
        for (int i = 0; i < FRAMES; i++) {
            assertEquals(i, video.frameAt((i + 0.5) / 24.0, dst));
            assertTrue(isFrame(dst, i), "frame " + i);
        }
    }

    @Test
    void anUnchangedFrameLeavesTheDestinationUntouched() {
        byte[] dst = new byte[W * H * 4];
        assertEquals(2, video.frameAt(2.5 / 24.0, dst));
        assertTrue(isFrame(dst, 2));
        byte[] marker = new byte[dst.length];
        Arrays.fill(marker, (byte) 0xAB);
        System.arraycopy(marker, 0, dst, 0, dst.length);
        assertEquals(2, video.frameAt(2.0 / 24.0 + 0.001, dst));
        assertArrayEquals(marker, dst);
        assertEquals(3, video.frameAt(3.0 / 24.0, dst), "frame boundary");
        assertTrue(isFrame(dst, 3));
    }

    @Test
    void seeksBackwardsAndClamps() {
        byte[] dst = new byte[W * H * 4];
        assertEquals(9, video.frameAt(9.5 / 24.0, dst));
        assertTrue(isFrame(dst, 9));
        assertEquals(4, video.frameAt(4.5 / 24.0, dst));
        assertTrue(isFrame(dst, 4));
        assertEquals(FRAMES - 1, video.frameAt(60.0, dst));
        assertTrue(isFrame(dst, FRAMES - 1));
        assertEquals(0, video.frameAt(-1.0, dst));
        assertTrue(isFrame(dst, 0));
    }

    @Test
    void rejectsASmallDestination() {
        assertThrows(IllegalArgumentException.class, () -> video.frameAt(0, new byte[W * H * 4 - 1]));
        assertThrows(IllegalArgumentException.class, () -> video.frameAt(0, null));
    }

    @Test
    void closeIsIdempotentAndStopsDecoding() {
        byte[] dst = new byte[W * H * 4];
        video.close();
        assertDoesNotThrow(video::close);
        Arrays.fill(dst, (byte) 7);
        assertEquals(-1, video.frameAt(0.2, dst));
        for (byte b : dst) {
            if (b != 7) throw new AssertionError("dst touched after close");
        }
    }

    @Test
    void rejectsGarbage() {
        byte[] garbage = new byte[4096];
        new Random(12345).nextBytes(garbage);
        IllegalArgumentException e = assertThrows(IllegalArgumentException.class, () -> CendaVideo.open(garbage));
        assertFalse(e.getMessage().isBlank(), "the native error text");
        assertThrows(IllegalArgumentException.class, () -> CendaVideo.open(new byte[0]));
    }
}
