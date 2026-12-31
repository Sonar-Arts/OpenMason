package com.openmason.engine.ui.masonry.textures;

import com.openmason.engine.ui.paint.MasonPaint;
import com.openmason.engine.ui.paint.Rect;
import com.openmason.engine.format.container.AssetFormat;
import org.junit.jupiter.api.Test;

import javax.imageio.ImageIO;
import java.awt.image.BufferedImage;
import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.function.IntBinaryOperator;
import java.util.zip.ZipEntry;
import java.util.zip.ZipOutputStream;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertFalse;
import static org.junit.jupiter.api.Assertions.assertNotNull;
import static org.junit.jupiter.api.Assertions.assertNotSame;
import static org.junit.jupiter.api.Assertions.assertNull;
import static org.junit.jupiter.api.Assertions.assertSame;
import static org.junit.jupiter.api.Assertions.assertTrue;

/** The layers of an .omt become one picture, and where a game's textures come from. */
class MTextureTest {

    private record Layer(boolean visible, float opacity, byte[] png) {
    }

    @Test
    void layerCompositingIsStraightAlphaSourceOverLikeTheTextureEditorsFormat() throws IOException {
        byte[] art = omt(2, 1, new Layer(true, 1f, png(2, 1, (x, y) -> 0xFFFF0000)),
            new Layer(true, 0.5f, png(2, 1, (x, y) -> x == 0 ? 0x800000FF : 0xFF00FF00)));
        int[] px = pixels(MTexture.loadFromOmtBytes("t", art));
        assertEquals("ffbf0040", Integer.toHexString(px[0]), "srcA = 128/255 * 0.5 = 0.251; red * 0.749 + blue * 0.251");
        assertEquals("ff808000", Integer.toHexString(px[1]), "an opaque layer at 50 %: half red, half green");
    }

    @Test
    void layersNotSizedLikeTheCanvasAreScaledNotDroppedAndHiddenOnesLeaveATransparentTexture() throws IOException {
        MTexture t = MTexture.loadFromOmtBytes("t", omt(4, 2,
            new Layer(true, 1f, png(2, 1, (x, y) -> x == 0 ? 0xFFFF0000 : 0xFF0000FF))));
        assertEquals(4, t.width());
        int[] px = pixels(t);
        assertEquals(0xFF, px[0] >> 16 & 0xFF, "left half red");
        assertEquals(0xFF, px[3] & 0xFF, "right half blue");

        MTexture empty = MTexture.loadFromOmtBytes("h", omt(5, 3, new Layer(false, 1f, png(5, 3, (x, y) -> -1))));
        assertNotNull(empty, "a texture with nothing visible is transparent, not missing");
        assertEquals(5, empty.width());
        assertEquals(3, empty.height());
        assertEquals(0xFF000000, pixels(empty)[0]);
    }

    @Test
    void whatIsNoTextureIsNull() {
        assertNull(MTexture.loadFromOmtBytes("junk", new byte[]{1, 2, 3}));
        assertNull(MTexture.loadFromResource("/none", path -> null, CARD));
        assertNull(MTexture.loadFromResource("/junk", path -> new ByteArrayInputStream(new byte[]{1, 2, 3}), CARD));
        assertNull(MTexture.loadFromResource("/broken", path -> {
            throw new IOException("broken disk");
        }, CARD));
    }

    /** A game's own file around a texture. */
    private static final AssetFormat CARD = AssetFormat.of("""
            {"name": "CARD", "texture": "art.omt", "fields": {"id": "$id", "art": "$texture"}}""");

    @Test
    void aTextureInAFileOfTheGames() throws IOException {
        ByteArrayOutputStream file = new ByteArrayOutputStream();
        try (ZipOutputStream zip = new ZipOutputStream(file)) {
            put(zip, "manifest.json", "{\"id\": \"ace\", \"art\": \"art.omt\"}".getBytes(StandardCharsets.UTF_8));
            put(zip, "art.omt", omt(3, 2, new Layer(true, 1f, png(3, 2, (x, y) -> -1))));
        }
        MTexture t = MTexture.loadFromResource("/ace.card", path -> new ByteArrayInputStream(file.toByteArray()), CARD);
        assertEquals(3, t.width());
        assertEquals(2, t.height());
    }

    @Test
    void aClosedTextureHasNoImage() throws IOException {
        MTexture t = MTexture.loadFromOmtBytes("t", omt(1, 1, new Layer(true, 1f, png(1, 1, (x, y) -> -1))));
        assertNotNull(t.image());
        t.close();
        assertNull(t.image());
    }

    @Test
    void theCacheClosesWhatWasReleasedAfterItsGrace() throws Exception {
        byte[] art = omt(1, 1, new Layer(true, 1f, png(1, 1, (x, y) -> -1)));
        MTextureCache cache = new MTextureCache();
        MTexture t = cache.get("k", key -> MTexture.loadFromOmtBytes(key, art));
        assertSame(t, cache.get("k", key -> null), "decoded once");
        cache.release("k");
        assertFalse(t.isClosed(), "a frame already holding the image may still be drawing it");
        Thread.sleep(550);
        assertNotSame(t, cache.get("k", key -> MTexture.loadFromOmtBytes(key, art)));
        assertTrue(t.isClosed());
        assertNull(t.image(), "a holder that missed the release draws nothing instead of a closed image");
        cache.disposeAll();
    }

    /** Drawn over opaque black, as ARGB. */
    private static int[] pixels(MTexture t) {
        try (MasonPaint.Surface surface = MasonPaint.Surface.raster(t.width(), t.height())) {
            surface.canvas().clear(0xFF000000).drawImageRect(t.image(), Rect.makeWH(t.width(), t.height()));
            int[] out = new int[t.width() * t.height()];
            for (int i = 0; i < out.length; i++) out[i] = surface.colorAt(i % t.width(), i / t.width());
            return out;
        }
    }

    private static byte[] png(int w, int h, IntBinaryOperator color) throws IOException {
        BufferedImage image = new BufferedImage(w, h, BufferedImage.TYPE_INT_ARGB);
        for (int y = 0; y < h; y++) {
            for (int x = 0; x < w; x++) image.setRGB(x, y, color.applyAsInt(x, y));
        }
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        ImageIO.write(image, "png", out);
        return out.toByteArray();
    }

    /** An archive of the Texture Editor, bottom layer first. */
    private static byte[] omt(int w, int h, Layer... layers) throws IOException {
        StringBuilder manifest = new StringBuilder("{\"version\":\"1.0\",\"canvasSize\":{\"width\":" + w + ",\"height\":" + h
            + "},\"layers\":[");
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        try (ZipOutputStream zip = new ZipOutputStream(out)) {
            for (int i = 0; i < layers.length; i++) {
                String file = "layer_" + i + ".png";
                manifest.append(i == 0 ? "" : ",").append("{\"name\":\"l").append(i).append("\",\"visible\":")
                    .append(layers[i].visible()).append(",\"opacity\":").append(layers[i].opacity())
                    .append(",\"dataFile\":\"").append(file).append("\"}");
                put(zip, file, layers[i].png());
            }
            manifest.append("],\"activeLayerIndex\":0}");
            put(zip, "manifest.json", manifest.toString().getBytes(StandardCharsets.UTF_8));
        }
        return out.toByteArray();
    }

    private static void put(ZipOutputStream zip, String name, byte[] bytes) throws IOException {
        zip.putNextEntry(new ZipEntry(name));
        zip.write(bytes);
        zip.closeEntry();
    }
}
