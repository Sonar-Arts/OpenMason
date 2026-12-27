package com.openmason.engine.ui.masonry.textures;

import com.openmason.engine.ui.paint.MasonPaint;
import com.openmason.engine.ui.paint.Image;
import com.openmason.engine.ui.paint.SamplingMode;
import com.openmason.engine.ui.paint.PixelFormat;
import com.openmason.engine.ui.paint.Rect;
import org.junit.jupiter.api.Test;

import javax.imageio.ImageIO;
import java.awt.image.BufferedImage;
import java.io.ByteArrayInputStream;
import java.io.ByteArrayOutputStream;
import java.io.IOException;

import static org.junit.jupiter.api.Assertions.assertArrayEquals;
import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertNotNull;

/**
 * A plain PNG texture decodes exactly as the game's own {@code Image.makeFromEncoded} (#299): a
 * document image of the menu logo draws the same pixels as the legacy screen's drawImageRect,
 * translucent edges included (a straight-alpha decode rounded those one level apart).
 */
class MTexturePngDecodeTest {

    @Test
    void aPngTextureDrawsLikeTheEncodedImage() throws IOException {
        byte[] png = translucentPng();
        Image legacy = Image.makeDeferredFromEncodedBytes(png);
        MTexture texture = MTexture.decode("test.png", png);
        assertNotNull(texture);
        assertArrayEquals(draw(legacy), draw(texture.image()));
    }

    /** Layers composite in straight alpha: a detour through premultiplied would cost translucent pixels a level. */
    @Test
    void translucentPixelsDecodeExactly() throws IOException {
        byte[] png = translucentPng();
        BufferedImage expected = ImageIO.read(new ByteArrayInputStream(png));
        byte[] rgba = Image.decode(png, PixelFormat.RGBA_UNPREMUL).bytes();
        for (int i = 0; i < 35; i++) {
            int argb = (rgba[i * 4 + 3] & 0xFF) << 24 | (rgba[i * 4] & 0xFF) << 16 | (rgba[i * 4 + 1] & 0xFF) << 8
                | rgba[i * 4 + 2] & 0xFF;
            if (argb >>> 24 != 0) {
                assertEquals(Integer.toHexString(expected.getRGB(i % 7, i / 7)), Integer.toHexString(argb), "pixel " + i);
            }
        }
    }

    /** 7x5 pixels of every alpha level band, so premultiply rounding shows. */
    private static byte[] translucentPng() throws IOException {
        BufferedImage image = new BufferedImage(7, 5, BufferedImage.TYPE_INT_ARGB);
        for (int y = 0; y < 5; y++) {
            for (int x = 0; x < 7; x++) {
                int a = (x * 37 + y * 11) % 256;
                image.setRGB(x, y, (a << 24) | (0x9A << 16) | ((x * 40) << 8) | (y * 50));
            }
        }
        ByteArrayOutputStream out = new ByteArrayOutputStream();
        ImageIO.write(image, "png", out);
        return out.toByteArray();
    }

    private static byte[] draw(Image img) {
        try (MasonPaint.Surface surface = MasonPaint.Surface.raster(40, 30)) {
            surface.canvas().clear(0xFF203040).drawImageRect(img, Rect.makeWH(img.getWidth(), img.getHeight()),
                Rect.makeXYWH(1.37f, 2.5f, 31.3f, 21.7f), SamplingMode.DEFAULT, null);
            return surface.readPixels();
        }
    }
}
