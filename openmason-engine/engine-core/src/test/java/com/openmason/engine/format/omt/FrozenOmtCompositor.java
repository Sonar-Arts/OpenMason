package com.openmason.engine.format.omt;


/**
 * FROZEN copy of the Java layer compositor (straight-alpha source-over, float math) as it was before OpenMason #3
 * moved {@link OmtCompositor}'s pixel math to Cenda ({@code co_omt_composite}). The parity oracle of
 * {@link OmtNativeParityTest}; never change its arithmetic to make a test pass.
 */
final class FrozenOmtCompositor {


    private FrozenOmtCompositor() {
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
    static OmtCompositor.Composited composite(OMTArchive archive, OmtCompositor.PngDecoder decoder) {
        if (archive == null || archive.layers().isEmpty()) {
            return null;
        }

        int width = archive.canvasSize().width();
        int height = archive.canvasSize().height();
        if (width <= 0 || height <= 0) {
            return null;
        }

        byte[] out = new byte[width * height * 4];
        boolean anyLayer = false;

        for (OMTArchive.Layer layer : archive.layers()) {
            if (!layer.visible() || layer.pngBytes() == null || layer.pngBytes().length == 0) {
                continue;
            }
            OmtCompositor.PngDecoder.Decoded decoded = decoder.decode(layer.pngBytes());
            if (decoded == null) {
                continue;
            }
            if (decoded.width() != width || decoded.height() != height) {
                continue;
            }

            blend(out, decoded.rgba(), clamp01(layer.opacity()));
            anyLayer = true;
        }

        return anyLayer ? new OmtCompositor.Composited(width, height, out) : null;
    }

    /** Standard source-over compositing of {@code src} onto {@code dst}, in place. */
    private static void blend(byte[] dst, byte[] src, float layerOpacity) {
        for (int i = 0; i < dst.length; i += 4) {
            float srcA = ((src[i + 3] & 0xFF) / 255.0f) * layerOpacity;
            if (srcA <= 0.0f) {
                continue;
            }
            float dstA = (dst[i + 3] & 0xFF) / 255.0f;
            float outA = srcA + dstA * (1.0f - srcA);
            if (outA <= 0.0f) {
                continue;
            }

            for (int c = 0; c < 3; c++) {
                float srcC = (src[i + c] & 0xFF) / 255.0f;
                float dstC = (dst[i + c] & 0xFF) / 255.0f;
                float outC = (srcC * srcA + dstC * dstA * (1.0f - srcA)) / outA;
                dst[i + c] = (byte) Math.round(clamp01(outC) * 255.0f);
            }
            dst[i + 3] = (byte) Math.round(clamp01(outA) * 255.0f);
        }
    }

    private static float clamp01(float v) {
        return v < 0.0f ? 0.0f : Math.min(v, 1.0f);
    }
}
