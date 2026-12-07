package com.openmason.engine.ui.runtime.paint;

import com.openmason.engine.format.omui.OmuiArchive;
import com.openmason.engine.ui.masonry.MasonryUI;
import com.openmason.engine.ui.paint.MasonPaint;
import com.openmason.engine.ui.rendering.MasonryBackend;
import com.openmason.engine.ui.runtime.UiDocumentInstance;
import com.openmason.engine.ui.runtime.UiRuntimeContext;
import io.github.humbleui.skija.Canvas;
import io.github.humbleui.skija.Picture;
import io.github.humbleui.skija.PictureRecorder;
import io.github.humbleui.skija.Typeface;
import io.github.humbleui.types.Rect;
import org.junit.jupiter.api.Test;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertThrows;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/**
 * OpenMason #4 (the Skia C++ toolchain): the spike. The visual-fixture scenes of {@link UiVisualFixtureTest} are
 * painted twice: by the Java raster reference (Skija, {@link RasterDocHost}), and natively by MasonPaint, which
 * replays the same draw calls (recorded as a Skia picture) on its own raster surface. Both sides run the same Skia
 * build, so the bar is 0 px: every pixel equal, premultiplied channel for channel.
 */
class MasonPaintSpikeTest {

    /** Masonry on a picture recorder: the same painter code, its draw calls captured instead of rasterized. */
    private static final class RecordingBackend extends MasonryBackend {
        private final PictureRecorder recorder = new PictureRecorder();
        private final Canvas canvas;

        RecordingBackend(int width, int height) {
            canvas = recorder.beginRecording(Rect.makeWH(width, height));
        }

        Picture finish() {
            return recorder.finishRecordingAsPicture();
        }

        @Override
        public Canvas getCanvas() {
            return canvas;
        }

        @Override
        public boolean isAvailable() {
            return true;
        }

        @Override
        public Typeface typeface() {
            return RasterDocHost.TYPEFACE;
        }

        @Override
        public void beginFrame(int width, int height, float pixelRatio) {
        }

        @Override
        public void endFrame() {
        }

        @Override
        public void dispose() {
            recorder.close();
        }
    }

    /** The scene's draw calls as serialized picture bytes (what RasterDocHost.render paints, backdrop included). */
    private static byte[] record(OmuiArchive doc, int width, int height, float scale) {
        try (RecordingBackend backend = new RecordingBackend(width, height)) {
            MasonryUI masonry = new MasonryUI(backend);
            MasonryContentMeasurer text = new MasonryContentMeasurer(() -> RasterDocHost.TYPEFACE, UiPaintHost.NONE);
            UiDocumentView view = new UiDocumentView(
                UiDocumentInstance.instantiate(doc, UiRuntimeContext.basic().withMeasurer(text)),
                new UiPainter(UiPaintHost.NONE, text));
            try {
                assertTrue(masonry.beginFrame(width, height, 1f), "recording frame did not open");
                try {
                    masonry.canvas().clear(RasterDocHost.BACKDROP);
                    view.render(masonry, width, height, scale, 1f);
                } finally {
                    masonry.endFrame();
                }
                try (Picture picture = backend.finish()) {
                    return picture.serializeToData().getBytes();
                }
            } finally {
                view.close();
                text.close();
                masonry.dispose();
            }
        }
    }

    private static void assertNativeMatchesJava(String name, OmuiArchive doc, int width, int height, float scale) {
        int[] java;
        try (RasterDocHost host = new RasterDocHost(doc, UiRuntimeContext.basic(), width, height).render(scale)) {
            java = host.backend.premultipliedRgba();
        }
        byte[] skp = record(doc, width, height, scale);
        int[] nativePixels;
        try (MasonPaint.Surface surface = MasonPaint.Surface.raster(width, height)) {
            surface.drawPicture(skp);
            nativePixels = surface.premultipliedRgba();
        }
        int differing = 0, first = -1, maxDelta = 0;
        for (int i = 0; i < java.length; i++) {
            if (java[i] == nativePixels[i]) continue;
            if (first < 0) first = i;
            differing++;
            for (int shift = 0; shift < 32; shift += 8) {
                maxDelta = Math.max(maxDelta, Math.abs((java[i] >>> shift & 0xFF) - (nativePixels[i] >>> shift & 0xFF)));
            }
        }
        System.out.println("[mason-paint] " + name + " " + width + "x" + height + ": " + differing + " of " + java.length
            + " pixels differ" + (differing == 0 ? "" : " (max channel delta " + maxDelta + ")") + ", picture "
            + skp.length + " bytes");
        assertEquals(0, differing, name + ": first difference at (" + (first % width) + ", " + (first / width)
            + "), max channel delta " + maxDelta);
    }

    private static void requireNative() {
        assumeTrue(com.openmason.engine.ui.cenda.CendaFlex.isAvailable(), "engine native library with the flex ABI not built");
        assumeTrue(MasonPaint.isAvailable(), "MasonPaint not built: " + MasonPaint.unavailableReason());
    }

    @Test
    void theLibraryIsTheSkiaSkijaLinks() {
        assumeTrue(MasonPaint.isAvailable(), "MasonPaint not built: " + MasonPaint.unavailableReason());
        // Skija 0.<milestone>.<patch>: the artifact version names the Skia milestone it wraps, and the native
        // library must carry that same milestone (cmake/MasonSkia.cmake and the pom's skija.version move together).
        int milestone = MasonPaint.skiaMilestone();
        assertTrue(milestone >= 143, "milestone " + milestone);
        assertTrue(MasonPaint.skiaRelease().startsWith("m" + milestone + "-"), MasonPaint.skiaRelease());
        String jar = io.github.humbleui.skija.Canvas.class.getProtectionDomain().getCodeSource().getLocation().getPath();
        java.util.regex.Matcher skija = java.util.regex.Pattern.compile("skija-shared-0\\.(\\d+)\\.").matcher(jar);
        assertTrue(skija.find(), "cannot read Skija's version from " + jar);
        assertEquals(Integer.parseInt(skija.group(1)), milestone, "Skija jar " + jar + " vs MasonPaint's Skia");
    }

    @Test
    void theMenuSceneMatchesTheJavaRasterAtZeroPixels() {
        requireNative();
        assertNativeMatchesJava("menu_x1", UiVisualFixtureTest.menu(), 480, 400, 1f);
    }

    @Test
    void theScaledMenuSceneMatchesTheJavaRasterAtZeroPixels() {
        requireNative();
        assertNativeMatchesJava("menu_x1_5", UiVisualFixtureTest.menu(), 720, 600, 1.5f);
    }

    @Test
    void theTextSceneMatchesTheJavaRasterAtZeroPixels() {
        requireNative();
        assertNativeMatchesJava("text_metrics", UiVisualFixtureTest.text(), 320, 300, 1f);
    }

    @Test
    void surfacesAreN32PremultipliedAndRefuseBadInput() {
        assumeTrue(MasonPaint.isAvailable(), "MasonPaint not built: " + MasonPaint.unavailableReason());
        try (MasonPaint.Surface surface = MasonPaint.Surface.raster(3, 2)) {
            // N32 is the platform's native 32-bit order (BGRA on Linux and Windows, RGBA on macOS): whatever it
            // is, it must be the one Skija's own N32 bitmaps use.
            assertEquals(io.github.humbleui.skija.ImageInfo.makeN32Premul(1, 1).getColorType()
                == io.github.humbleui.skija.ColorType.BGRA_8888, surface.isBgra());
            for (int px : surface.premultipliedRgba()) assertEquals(0, px, "a new surface is transparent");
            surface.clear(0x80FF0000);  // half-transparent red, stored premultiplied
            for (int px : surface.premultipliedRgba()) assertEquals(0x80000080, px);
            assertThrows(IllegalStateException.class, () -> surface.drawPicture(new byte[]{1, 2, 3, 4}));
            surface.flush();
        }
        assertThrows(IllegalArgumentException.class, () -> MasonPaint.Surface.raster(0, 4));
    }
}
