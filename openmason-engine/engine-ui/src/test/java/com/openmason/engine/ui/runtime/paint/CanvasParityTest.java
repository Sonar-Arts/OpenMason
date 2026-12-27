package com.openmason.engine.ui.runtime.paint;

import com.openmason.engine.ui.paint.Canvas;
import com.openmason.engine.ui.paint.ColorFilter;
import com.openmason.engine.ui.paint.FilterTileMode;
import com.openmason.engine.ui.paint.Font;
import com.openmason.engine.ui.paint.Image;
import com.openmason.engine.ui.paint.ImageFilter;
import com.openmason.engine.ui.paint.MasonPaint;
import com.openmason.engine.ui.paint.Matrix33;
import com.openmason.engine.ui.paint.Paint;
import com.openmason.engine.ui.paint.PaintMode;
import com.openmason.engine.ui.paint.PaintStrokeCap;
import com.openmason.engine.ui.paint.PaintStrokeJoin;
import com.openmason.engine.ui.paint.PathBuilder;
import com.openmason.engine.ui.paint.PixelFormat;
import com.openmason.engine.ui.paint.RRect;
import com.openmason.engine.ui.paint.Rect;
import com.openmason.engine.ui.paint.RuntimeEffect;
import com.openmason.engine.ui.paint.SamplingMode;
import com.openmason.engine.ui.paint.Shader;
import com.openmason.engine.ui.paint.Typeface;
import org.junit.jupiter.api.Test;

import java.io.IOException;
import java.io.InputStream;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.util.function.Consumer;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertThrows;
import static org.junit.jupiter.api.Assertions.assertTrue;

/**
 * The Mason canvas ({@code engine.ui.paint}, OpenMason #5) against Skija, which painted every UI baseline: the same
 * calls on both, on raster surfaces of the same kind, must give the same pixels, all of them. Skija is a test
 * dependency for this alone.
 */
class CanvasParityTest {

    private static final int W = 160;
    private static final int H = 120;
    private static final byte[] FONT = resource("/fonts/Minecraft.ttf");
    private static final Typeface FACE = Typeface.makeFromData(FONT);
    private static final io.github.humbleui.skija.Typeface SKIJA_FACE =
        io.github.humbleui.skija.FontMgr.getDefault().makeFromData(io.github.humbleui.skija.Data.makeFromBytes(FONT));

    private static byte[] resource(String path) {
        try (InputStream in = CanvasParityTest.class.getResourceAsStream(path)) {
            return in.readAllBytes();
        } catch (IOException e) {
            throw new IllegalStateException(e);
        }
    }

    private static void same(Consumer<Canvas> ours, Consumer<io.github.humbleui.skija.Canvas> skija) {
        byte[] actual;
        try (MasonPaint.Surface surface = MasonPaint.Surface.raster(W, H)) {
            surface.canvas().clear(0xFF203040);
            ours.accept(surface.canvas());
            assertEquals(1, surface.canvas().getSaveCount(), "unbalanced saves");
            actual = surface.readPixels();
        }
        byte[] expected;
        try (var bitmap = new io.github.humbleui.skija.Bitmap()) {
            bitmap.allocPixels(io.github.humbleui.skija.ImageInfo.makeN32Premul(W, H));
            bitmap.erase(0);
            try (var canvas = new io.github.humbleui.skija.Canvas(bitmap)) {
                canvas.clear(0xFF203040);
                skija.accept(canvas);
            }
            expected = bitmap.readPixels();
        }
        int differing = 0;
        int painted = 0;
        for (int i = 0; i < expected.length; i += 4) {
            boolean differs = false;
            boolean backdrop = true;
            for (int c = 0; c < 4; c++) {
                differs |= expected[i + c] != actual[i + c];
                backdrop &= expected[i + c] == expected[c];
            }
            differing += differs ? 1 : 0;
            painted += backdrop ? 0 : 1;
        }
        assertTrue(painted > 40, "the scene drew nothing to compare (" + painted + " pixels)");
        assertEquals(0, differing, "pixels that differ from Skija");
    }

    @Test
    void theLibraryIsTheSkiaSkijaLinks() {
        // Skija 0.<milestone>.<patch>: cmake/MasonSkia.cmake and the pom's skija.version move together.
        String jar = io.github.humbleui.skija.Canvas.class.getProtectionDomain().getCodeSource().getLocation().getPath();
        assertTrue(jar.contains("skija-shared-0." + MasonPaint.skiaMilestone() + "."), jar);
        assertTrue(MasonPaint.skiaRelease().startsWith("m" + MasonPaint.skiaMilestone() + "-"));
    }

    @Test
    void fillsAndStrokes() {
        same(c -> {
            c.drawRect(Rect.makeXYWH(3.3f, 4.6f, 40.2f, 21.1f), new Paint().setColor(0x80FF8040));
            c.drawRect(Rect.makeXYWH(3.3f, 30.6f, 40.2f, 21.1f), new Paint().setColor(0xFFFF8040).setAntiAlias(false));
            c.drawRRect(RRect.makeXYWH(50.5f, 4.25f, 50, 30, 7), new Paint().setColor(0xF04E4E4E));
            c.drawRRect(RRect.makeXYWH(50.5f, 40.25f, 50, 30, 9, 9, 0, 0), new Paint().setColor(0xFF4E8E4E));
            c.drawRRect(RRect.makeLTRB(105, 5, 155, 35, 4), new Paint().setColor(0xFFFFDC64).setMode(PaintMode.STROKE)
                .setStrokeWidth(2.5f));
            c.drawCircle(130, 60, 17.3f, new Paint().setColor(0xFFFFFFFF).setAlphaf(0.333f));
            c.drawLine(5, 110, 150, 80, new Paint().setColor(0xFFE02020).setMode(PaintMode.STROKE).setStrokeWidth(5)
                .setStrokeCap(PaintStrokeCap.ROUND));
            c.drawLine(5, 90, 60, 100, new Paint().setColor(0xFF20E020).setMode(PaintMode.STROKE).setStrokeWidth(4)
                .setStrokeCap(PaintStrokeCap.SQUARE).setAlpha(77));
            c.drawArc(60, 75, 100, 115, 30, 250, false, new Paint().setMode(PaintMode.STROKE).setStrokeWidth(3));
            c.drawArc(110, 80, 150, 118, -90, 130, true, new Paint().setColor(0xFF66CCFF));
        }, c -> {
            c.drawRect(r(3.3f, 4.6f, 40.2f, 21.1f), p().setColor(0x80FF8040));
            c.drawRect(r(3.3f, 30.6f, 40.2f, 21.1f), p().setColor(0xFFFF8040).setAntiAlias(false));
            c.drawRRect(io.github.humbleui.types.RRect.makeXYWH(50.5f, 4.25f, 50, 30, 7), p().setColor(0xF04E4E4E));
            c.drawRRect(io.github.humbleui.types.RRect.makeXYWH(50.5f, 40.25f, 50, 30, 9, 9, 0, 0),
                p().setColor(0xFF4E8E4E));
            c.drawRRect(io.github.humbleui.types.RRect.makeLTRB(105, 5, 155, 35, 4), p().setColor(0xFFFFDC64)
                .setMode(io.github.humbleui.skija.PaintMode.STROKE).setStrokeWidth(2.5f));
            c.drawCircle(130, 60, 17.3f, p().setColor(0xFFFFFFFF).setAlphaf(0.333f));
            c.drawLine(5, 110, 150, 80, p().setColor(0xFFE02020).setMode(io.github.humbleui.skija.PaintMode.STROKE)
                .setStrokeWidth(5).setStrokeCap(io.github.humbleui.skija.PaintStrokeCap.ROUND));
            c.drawLine(5, 90, 60, 100, p().setColor(0xFF20E020).setMode(io.github.humbleui.skija.PaintMode.STROKE)
                .setStrokeWidth(4).setStrokeCap(io.github.humbleui.skija.PaintStrokeCap.SQUARE).setAlpha(77));
            c.drawArc(60, 75, 100, 115, 30, 250, false, p().setMode(io.github.humbleui.skija.PaintMode.STROKE)
                .setStrokeWidth(3));
            c.drawArc(110, 80, 150, 118, -90, 130, true, p().setColor(0xFF66CCFF));
        });
    }

    @Test
    void matricesClipsAndLayers() {
        same(c -> {
            int all = c.save();
            c.translate(80, 60).rotate(12).scale(1.1f, 0.9f).translate(-80, -60);
            c.clipRRect(RRect.makeXYWH(20, 15, 120, 90, 20), true);
            c.saveLayer(null, new Paint().setAlphaf(0.63f));
            c.drawRect(Rect.makeWH(W, H), new Paint().setColor(0xFFFFDC64));
            c.saveLayerAlpha(Rect.makeXYWH(30, 30, 60, 60), 90);
            c.drawCircle(60, 60, 28, new Paint().setColor(0xFF3355AA));
            c.restore();
            c.restoreToCount(all);
            c.save();
            c.concat(new Matrix33(1, 0.2f, 3, 0, 1, 2, 0, 0, 1));
            c.clipRect(Rect.makeXYWH(5.4f, 80.7f, 60, 30));
            c.clipRect(Rect.makeXYWH(8.4f, 84.2f, 60, 30), true);
            c.drawRect(Rect.makeWH(W, H), new Paint().setColor(0xFFAA2255));
            c.restore();
        }, c -> {
            int all = c.save();
            c.translate(80, 60).rotate(12).scale(1.1f, 0.9f).translate(-80, -60);
            c.clipRRect(io.github.humbleui.types.RRect.makeXYWH(20, 15, 120, 90, 20), true);
            c.saveLayer(null, p().setAlphaf(0.63f));
            c.drawRect(io.github.humbleui.types.Rect.makeWH(W, H), p().setColor(0xFFFFDC64));
            c.saveLayerAlpha(r(30, 30, 60, 60), 90);
            c.drawCircle(60, 60, 28, p().setColor(0xFF3355AA));
            c.restore();
            c.restoreToCount(all);
            c.save();
            c.concat(new io.github.humbleui.skija.Matrix33(1, 0.2f, 3, 0, 1, 2, 0, 0, 1));
            c.clipRect(r(5.4f, 80.7f, 60, 30));
            c.clipRect(r(8.4f, 84.2f, 60, 30), true);
            c.drawRect(io.github.humbleui.types.Rect.makeWH(W, H), p().setColor(0xFFAA2255));
            c.restore();
        });
    }

    @Test
    void pathsAndTheirClips() {
        same(c -> {
            try (PathBuilder b = new PathBuilder()) {
                var star = b.moveTo(80, 5).lineTo(110, 110).lineTo(20, 40).lineTo(140, 40).lineTo(50, 110).closePath().build();
                c.drawPath(star, new Paint().setColor(0xC0FFFFFF));
                c.drawPath(star, new Paint().setColor(0xFF000000).setMode(PaintMode.STROKE).setStrokeWidth(3)
                    .setStrokeJoin(PaintStrokeJoin.ROUND));
                c.save();
                c.clipPath(star, true);
                c.drawRect(Rect.makeXYWH(0, 50, W, 30), new Paint().setColor(0xFFDD3311));
                c.restore();
            }
        }, c -> {
            try (var b = new io.github.humbleui.skija.PathBuilder()) {
                var star = b.moveTo(80, 5).lineTo(110, 110).lineTo(20, 40).lineTo(140, 40).lineTo(50, 110).closePath().build();
                c.drawPath(star, p().setColor(0xC0FFFFFF));
                c.drawPath(star, p().setColor(0xFF000000).setMode(io.github.humbleui.skija.PaintMode.STROKE)
                    .setStrokeWidth(3).setStrokeJoin(io.github.humbleui.skija.PaintStrokeJoin.ROUND));
                c.save();
                c.clipPath(star, true);
                c.drawRect(r(0, 50, W, 30), p().setColor(0xFFDD3311));
                c.restore();
            }
        });
    }

    @Test
    void textAndItsMeasures() {
        String[] lines = {"Resume Game", "W\u00e4hrung: 42 \u20ac", "a,b.c!? [x]"};
        float[] sizes = {8, 13.5f, 18, 27.3f};
        for (float size : sizes) {
            try (Font f = new Font(FACE, size);
                 var s = new io.github.humbleui.skija.Font(SKIJA_FACE, size)) {
                assertEquals(s.getMetrics().getAscent(), f.getMetrics().getAscent());
                assertEquals(s.getMetrics().getDescent(), f.getMetrics().getDescent());
                for (String line : lines) {
                    assertEquals(s.measureTextWidth(line), f.measureTextWidth(line), line + " at " + size);
                }
                assertEquals(s.getUTF32Glyph('W'), f.getUTF32Glyph('W'));
                assertEquals(0, f.getUTF32Glyph(0x1F600), "no emoji in the house font");
            }
        }
        same(c -> {
            float y = 0;
            for (float size : sizes) {
                y += size + 2;
                c.drawString(lines[0], 3.4f, y, new Font(FACE, size), new Paint().setColor(0xFFFFFFFF));
                c.drawString(lines[1], 80.7f, y, new Font(FACE, size).setSubpixel(true).setEmboldened(true).setSkewX(-0.2f),
                    new Paint().setColor(0xB0FFDC64));
            }
        }, c -> {
            float y = 0;
            for (float size : sizes) {
                y += size + 2;
                c.drawString(lines[0], 3.4f, y, new io.github.humbleui.skija.Font(SKIJA_FACE, size), p().setColor(0xFFFFFFFF));
                c.drawString(lines[1], 80.7f, y, new io.github.humbleui.skija.Font(SKIJA_FACE, size).setSubpixel(true)
                    .setHinting(io.github.humbleui.skija.FontHinting.SLIGHT).setEmboldened(true).setSkewX(-0.2f),
                    p().setColor(0xB0FFDC64));
            }
        });
    }

    @Test
    void imagesShadersAndFilters() {
        byte[] px = new byte[8 * 6 * 4];
        for (int i = 0; i < px.length; i++) {
            px[i] = (byte) (i % 4 == 3 ? 128 + i : i * 37);
        }
        Image image = Image.makeRaster(8, 6, PixelFormat.RGBA_UNPREMUL, px, 32);
        var skijaImage = io.github.humbleui.skija.Image.makeRasterFromBytes(new io.github.humbleui.skija.ImageInfo(8, 6,
            io.github.humbleui.skija.ColorType.RGBA_8888, io.github.humbleui.skija.ColorAlphaType.UNPREMUL), px, 32);
        int[] colors = {0xFFFFFFFF, 0x4000FF00, 0x00000000};
        float[] stops = {0, 0.4f, 1};
        same(c -> {
            c.drawImageRect(image, Rect.makeXYWH(2, 2, 40, 30));
            c.drawImageRect(image, Rect.makeXYWH(1, 1, 5, 4), Rect.makeXYWH(50.3f, 2.1f, 41.7f, 30), SamplingMode.LINEAR,
                new Paint().setAlphaf(0.7f).setColorFilter(ColorFilter.makeModulate(0xFF80C0FF)));
            c.drawImageRect(image.makeSubset(2, 1, 4, 4), Rect.makeXYWH(100, 8, 30, 30),
                new Paint().setImageFilter(ImageFilter.makeDropShadow(3, 4, 2.5f, 0xC0000000)));
            Shader tiles = image.makeShader(FilterTileMode.REPEAT, FilterTileMode.CLAMP, SamplingMode.DEFAULT,
                Matrix33.makeScale(2.5f, 3).makeConcat(Matrix33.makeTranslate(-0.25f, 0.5f)));
            c.drawRect(Rect.makeXYWH(5, 45, 70, 40), new Paint().setShader(tiles));
            c.drawCircle(120, 80, 35, new Paint().setShader(Shader.makeRadialGradient(120, 80, 35, colors, stops)));
        }, c -> {
            c.drawImageRect(skijaImage, r(2, 2, 40, 30));
            c.drawImageRect(skijaImage, r(1, 1, 5, 4), r(50.3f, 2.1f, 41.7f, 30),
                io.github.humbleui.skija.SamplingMode.LINEAR, p().setAlphaf(0.7f).setColorFilter(
                    io.github.humbleui.skija.ColorFilter.makeBlend(0xFF80C0FF, io.github.humbleui.skija.BlendMode.MODULATE)),
                true);
            c.drawImageRect(skijaImage.makeSubset(io.github.humbleui.types.IRect.makeXYWH(2, 1, 4, 4)), r(100, 8, 30, 30),
                p().setImageFilter(io.github.humbleui.skija.ImageFilter.makeDropShadow(3, 4, 2.5f, 2.5f, 0xC0000000)));
            var m = io.github.humbleui.skija.Matrix33.makeScale(2.5f, 3)
                .makeConcat(io.github.humbleui.skija.Matrix33.makeTranslate(-0.25f, 0.5f));
            c.drawRect(r(5, 45, 70, 40), p().setShader(skijaImage.makeShader(
                io.github.humbleui.skija.FilterTileMode.REPEAT, io.github.humbleui.skija.FilterTileMode.CLAMP,
                io.github.humbleui.skija.SamplingMode.DEFAULT, m)));
            c.drawCircle(120, 80, 35, p().setShader(io.github.humbleui.skija.Shader.makeRadialGradient(120, 80, 35, colors,
                stops, io.github.humbleui.skija.GradientStyle.DEFAULT.withPremul(true))));
        });
    }

    @Test
    void effects() {
        String sksl = "uniform shader src; uniform float2 k; half4 main(float2 p) { return src.eval(p * k).bgra; }";
        byte[] uniforms = ByteBuffer.allocate(8).order(ByteOrder.LITTLE_ENDIAN).putFloat(0.5f).putFloat(0.25f).array();
        byte[] px = new byte[64 * 64 * 4];
        for (int i = 0; i < px.length; i++) {
            px[i] = (byte) (i % 4 == 3 ? 255 : i / 7);
        }
        Image image = Image.makeRaster(64, 64, PixelFormat.RGBA_OPAQUE, px, 256);
        var skijaImage = io.github.humbleui.skija.Image.makeRasterFromBytes(new io.github.humbleui.skija.ImageInfo(64, 64,
            io.github.humbleui.skija.ColorType.RGBA_8888, io.github.humbleui.skija.ColorAlphaType.OPAQUE), px, 256);
        RuntimeEffect effect = RuntimeEffect.makeForShader(sksl);
        assertEquals(8, effect.getUniformSize());
        same(c -> c.drawRect(Rect.makeWH(W, H), new Paint().setShader(effect.makeShader(uniforms,
            image.makeShader(FilterTileMode.CLAMP, FilterTileMode.CLAMP, SamplingMode.LINEAR, null)))),
            c -> c.drawRect(io.github.humbleui.types.Rect.makeWH(W, H), p().setShader(
                io.github.humbleui.skija.RuntimeEffect.makeForShader(sksl).makeShader(
                    io.github.humbleui.skija.Data.makeFromBytes(uniforms), new io.github.humbleui.skija.Shader[]{
                        skijaImage.makeShader(io.github.humbleui.skija.FilterTileMode.CLAMP,
                            io.github.humbleui.skija.FilterTileMode.CLAMP, io.github.humbleui.skija.SamplingMode.LINEAR,
                            null)}))));
        assertThrows(IllegalArgumentException.class, () -> RuntimeEffect.makeForShader("half4 main() {"));
    }

    @Test
    void queriesFollowTheMatrixAndClip() {
        try (MasonPaint.Surface surface = MasonPaint.Surface.raster(W, H)) {
            Canvas c = surface.canvas();
            c.save();
            c.translate(10, 20).clipRect(Rect.makeWH(30, 40));
            Rect clip = c.getLocalClipBounds();
            assertTrue(clip.left() <= 0 && clip.right() >= 30 && clip.right() <= 32, clip.toString());
            assertTrue(c.quickReject(Rect.makeXYWH(50, 0, 10, 10)));
            assertTrue(!c.quickReject(Rect.makeXYWH(20, 0, 10, 10)));
            c.restore();
        }
    }

    @Test
    void misuseIsLoud() {
        assertThrows(IllegalArgumentException.class, () -> MasonPaint.Surface.raster(0, 4));
        assertThrows(IllegalArgumentException.class, () -> Typeface.makeFromData(new byte[]{1, 2, 3}));
        assertThrows(IllegalArgumentException.class, () -> Image.makeDeferredFromEncodedBytes(new byte[]{1, 2, 3}));
        assertThrows(IllegalArgumentException.class, () -> Image.decode(new byte[]{1, 2, 3}, PixelFormat.N32_PREMUL));
        Image closed = Image.makeRaster(1, 1, PixelFormat.RGBA_PREMUL, new byte[4], 4);
        closed.close();
        closed.close();
        assertTrue(closed.isClosed());
        try (MasonPaint.Surface surface = MasonPaint.Surface.raster(4, 4)) {
            assertThrows(IllegalStateException.class, () -> surface.canvas().drawImageRect(closed, Rect.makeWH(4, 4)));
        }
    }

    private static io.github.humbleui.skija.Paint p() {
        return new io.github.humbleui.skija.Paint();
    }

    private static io.github.humbleui.types.Rect r(float x, float y, float w, float h) {
        return io.github.humbleui.types.Rect.makeXYWH(x, y, w, h);
    }
}
