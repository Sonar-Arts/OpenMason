package com.openmason.engine.ui.masonry.textures;

import com.openmason.engine.format.spi.Formats;
import com.openmason.engine.ui.paint.Image;
import com.openmason.engine.ui.paint.PixelFormat;

import java.io.IOException;
import java.io.InputStream;

/**
 * A texture a game draws itself: an OMT, bare or in a registered texture container (a game's
 * {@code .sbt}), its visible layers composited natively into one {@link Image} ({@link Image#fromOmt}).
 * Documents' textures are the runtime's own.
 */
public final class MTexture implements AutoCloseable {

    private final Image image;

    private MTexture(Image image) {
        this.image = image;
    }

    /** The composited image; null once the texture is {@link #close closed} (a caller still holding a released texture draws nothing). */
    public Image image() { return isClosed() ? null : image; }
    public boolean isClosed() { return image.isClosed(); }
    public int width()   { return image.getWidth(); }
    public int height()  { return image.getHeight(); }

    @Override
    public void close() {
        image.close();
    }

    /** Opens a resource stream; {@code null} when it does not exist. */
    @FunctionalInterface
    public interface ResourceOpener {
        InputStream open(String path) throws IOException;
    }

    /**
     * Load a texture container through {@code opener}, which belongs to the module that owns the
     * resource (JPMS hides game resources from the engine), e.g.
     * {@code path -> Game.class.getResourceAsStream(path)}.
     *
     * @param resourcePath e.g. {@code "/ui/shared/game/ui/hud/heart_full.sbt"}
     * @return a ready-to-draw texture, or {@code null} if loading failed
     */
    public static MTexture loadFromResource(String resourcePath, ResourceOpener opener) {
        byte[] container;
        try (InputStream in = opener.open(resourcePath)) {
            if (in == null) {
                System.err.println("[MTexture] Missing texture resource: " + resourcePath);
                return null;
            }
            container = in.readAllBytes();
        } catch (IOException e) {
            System.err.println("[MTexture] Failed to read texture resource " + resourcePath
                    + ": " + e.getMessage());
            return null;
        }
        byte[] omt = Formats.unwrapTexture(container);
        if (omt == null) {
            System.err.println("[MTexture] " + resourcePath + " is not a registered texture container "
                    + Formats.textureContainerExtensions());
            return null;
        }
        return loadFromOmtBytes(resourcePath, omt);
    }

    /**
     * A texture from raw OMT bytes (e.g. unwrapped from a texture-only SBO).
     *
     * @param name for diagnostics only
     * @return a ready-to-draw texture, or {@code null} if decoding failed
     */
    public static MTexture loadFromOmtBytes(String name, byte[] omt) {
        if (omt == null || omt.length == 0) return null;
        try {
            return new MTexture(Image.fromOmt(omt));
        } catch (IllegalArgumentException e) {
            System.err.println("[MTexture] Failed to decode OMT bytes for " + name + ": " + e.getMessage());
            return null;
        }
    }

    /** Straight-alpha RGBA bytes as an image; Skia premultiplies once, at draw time. */
    public static Image rgbaImage(int w, int h, byte[] rgba) {
        return Image.makeRaster(w, h, PixelFormat.RGBA_UNPREMUL, rgba, w * 4L);
    }
}
