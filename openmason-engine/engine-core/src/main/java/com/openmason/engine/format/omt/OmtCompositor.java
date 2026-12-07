package com.openmason.engine.format.omt;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;
import java.util.ArrayList;
import java.util.List;
import org.slf4j.Logger;
import org.slf4j.LoggerFactory;

/**
 * Flattens an {@link OMTArchive}'s visible layers into a single RGBA image.
 *
 * <p>A {@code .omt} is a layer stack, so taking any one layer's PNG is wrong: a texture
 * authored across several layers loses everything above the one picked, and a model whose
 * base layer is still empty comes out fully transparent — which renders black. Compositing
 * is what the texture editor has always done when it hands a texture to the viewport; this
 * is the same rule for hosts that only have the archive bytes.
 *
 * <p>Choosing the layers (visible, decodable, canvas-sized) happens here; the pixel math is native (Cenda
 * {@code co_omt_composite}, OpenMason #3), bit for bit the Java loop it replaced. There is no Java fallback.
 */
public final class OmtCompositor {

    private static final Logger logger = LoggerFactory.getLogger(OmtCompositor.class);

    /** A flattened image, as tightly-packed RGBA bytes. */
    public record Composited(int width, int height, byte[] rgba) {
    }

    private OmtCompositor() {
        throw new UnsupportedOperationException("Utility class");
    }

    /**
     * Composite every visible layer, bottom to top, with source-over alpha blending.
     *
     * @param archive        the parsed archive
     * @param decoder        decodes one layer's PNG into RGBA; supplied by the caller so
     *                       this stays free of any particular image library
     * @return the flattened image, or null when there is nothing visible to draw
     */
    public static Composited composite(OMTArchive archive, PngDecoder decoder) {
        if (archive == null || archive.layers().isEmpty()) {
            return null;
        }

        int width = archive.canvasSize().width();
        int height = archive.canvasSize().height();
        if (width <= 0 || height <= 0) {
            return null;
        }
        int bytes = Math.multiplyExact(Math.multiplyExact(width, height), 4);

        List<byte[]> pixels = new ArrayList<>();
        List<Float> opacities = new ArrayList<>();
        for (OMTArchive.Layer layer : archive.layers()) {
            if (!layer.visible() || layer.pngBytes() == null || layer.pngBytes().length == 0) {
                continue;
            }
            PngDecoder.Decoded decoded = decoder.decode(layer.pngBytes());
            if (decoded == null) {
                logger.warn("Could not decode layer '{}'; skipping", layer.name());
                continue;
            }
            if (decoded.width() != width || decoded.height() != height) {
                logger.warn("Layer '{}' is {}x{} but the canvas is {}x{}; skipping",
                        layer.name(), decoded.width(), decoded.height(), width, height);
                continue;
            }
            if (decoded.rgba() == null || decoded.rgba().length < bytes) {
                logger.warn("Layer '{}' decoded to too few pixels; skipping", layer.name());
                continue;
            }
            pixels.add(decoded.rgba());
            opacities.add(layer.opacity());
        }
        if (pixels.isEmpty()) {
            return null;
        }
        return new Composited(width, height, blend(pixels, opacities, bytes));
    }

    /** The native source-over blend ({@code co_omt_composite}): one call for the whole stack. */
    private static byte[] blend(List<byte[]> layers, List<Float> opacities, int bytes) {
        if (!CendaOmt.isAvailable()) {
            throw new IllegalStateException("Cenda model module unavailable: " + CendaOmt.unavailableReason());
        }
        try (Arena arena = Arena.ofConfined()) {
            int n = layers.size();
            MemorySegment pointers = arena.allocate(CendaOmt.ADDR, n);
            MemorySegment weights = arena.allocate(CendaOmt.F32, n);
            for (int i = 0; i < n; i++) {
                MemorySegment layer = arena.allocate(bytes);
                MemorySegment.copy(layers.get(i), 0, layer, ValueLayout.JAVA_BYTE, 0, bytes);
                pointers.setAtIndex(CendaOmt.ADDR, i, layer);
                weights.setAtIndex(CendaOmt.F32, i, opacities.get(i));
            }
            MemorySegment out = arena.allocate(bytes);
            int rc = (int) CendaOmt.COMPOSITE.invokeExact(pointers, weights, n, (long) (bytes / 4), out);
            if (rc < 0) {
                throw new IllegalStateException("co_omt_composite: " + CendaOmt.lastError());
            }
            return out.toArray(ValueLayout.JAVA_BYTE);
        } catch (Throwable t) {
            throw CendaOmt.rethrow(t);
        }
    }

    /** Decodes a PNG to tightly-packed RGBA. */
    @FunctionalInterface
    public interface PngDecoder {

        record Decoded(int width, int height, byte[] rgba) {
        }

        /** @return the decoded image, or null if it could not be read */
        Decoded decode(byte[] pngBytes);
    }
}
