package com.openmason.engine.ui.rendering;

import com.openmason.engine.ui.masonry.MClipboard;
import com.openmason.engine.ui.masonry.MasonryEnvironment;
import com.openmason.engine.ui.masonry.MasonryUI;
import com.openmason.engine.ui.masonry.textures.MTextureCache;
import org.junit.jupiter.api.AfterEach;
import org.junit.jupiter.api.Test;

import java.util.concurrent.atomic.AtomicInteger;

import static org.junit.jupiter.api.Assertions.*;

/** GL-free parts of the #286 render contract: targets, services, ownership. */
class MasonryRenderingContractTest {

    @AfterEach
    void resetEnvironment() {
        MasonryEnvironment.reset();
    }

    @Test
    void targetsValidateAndDescribeTheirPolicy() {
        UiRenderTarget game = UiRenderTarget.gameWindow(800, 600, 2f);
        assertEquals(0, game.framebufferId());
        assertEquals(UiRenderTarget.Origin.BOTTOM_LEFT, game.origin());
        assertEquals(GlStatePolicy.RESET_TO_BASELINE, game.policy());

        UiRenderTarget preview = UiRenderTarget.offscreen(7, 64, 32, Float.NaN);
        assertEquals(UiRenderTarget.Origin.TOP_LEFT, preview.origin());
        assertEquals(GlStatePolicy.RESTORE, preview.policy());
        assertEquals(1f, preview.pixelRatio(), "a bad pixel ratio falls back to 1");

        assertThrows(IllegalArgumentException.class, () -> UiRenderTarget.offscreen(1, 0, 10, 1f));
        assertThrows(IllegalArgumentException.class, () -> UiRenderTarget.offscreen(-1, 10, 10, 1f));
    }

    @Test
    void anUninitializedGpuBackendIgnoresFramesInsteadOfTouchingGl() {
        GpuMasonryBackend gpu = new GpuMasonryBackend();
        assertFalse(gpu.isAvailable());
        gpu.beginFrame(100, 100, 1f);
        gpu.endFrame();
        assertThrows(IllegalStateException.class, gpu::getCanvas);
        assertFalse(new MasonryUI(gpu).beginFrame(100, 100, 1f), "MasonryUI skips frames it cannot draw");
        gpu.dispose();
    }

    @Test
    void theTextureCacheOwnsItsTexturesAndRemembersFailures() {
        MTextureCache cache = new MTextureCache();
        AtomicInteger loads = new AtomicInteger();
        assertNull(cache.get("missing", k -> {
            loads.incrementAndGet();
            return null;
        }));
        for (int frame = 0; frame < 50; frame++) {
            assertNull(cache.get("missing", k -> {
                loads.incrementAndGet();
                return null;
            }));
        }
        assertEquals(1, loads.get(), "a failure is not retried per frame");

        cache.release("missing");
        assertNull(cache.get("missing", k -> {
            loads.incrementAndGet();
            return null;
        }));
        assertEquals(2, loads.get(), "a released failure is tried again");
        cache.disposeAll();
    }

    @Test
    void hostServicesDefaultToNeutralAndCanBeInstalled() {
        assertEquals(1f, MasonryEnvironment.uiScale());
        MClipboard.write("local");
        assertEquals("local", MClipboard.read(), "headless default is a process-local clipboard");

        MasonryEnvironment.installUiScale(() -> 1.5f);
        StringBuilder system = new StringBuilder();
        MasonryEnvironment.installClipboard(new MasonryEnvironment.ClipboardProvider() {
            @Override
            public String read() {
                throw new IllegalStateException("window gone");
            }

            @Override
            public void write(String text) {
                system.append(text);
            }
        });
        assertEquals(1.5f, MasonryEnvironment.uiScale());
        MClipboard.write("x");
        assertEquals("x", system.toString());
        assertEquals("", MClipboard.read(), "a failing host clipboard reads as empty, never throws");
    }
}
