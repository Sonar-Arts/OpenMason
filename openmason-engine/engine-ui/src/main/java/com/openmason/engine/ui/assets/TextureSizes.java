package com.openmason.engine.ui.assets;

import com.openmason.engine.format.omui.UiBytes;
import com.openmason.engine.format.omui.io.WireList;

import java.util.List;

/**
 * Pixel size of texture bytes without decoding pixels or touching a GPU (#294): an SBT's or
 * OMT's canvas, or a PNG's header, a game's own container unwrapped by its {@code TextureDecoder}. Used to check sprite regions in headless tools (export planning, editors).
 */
public final class TextureSizes {

    private TextureSizes() {
    }

    /** @return {width, height}, or null when the bytes are not a texture this engine reads */
    public static int[] of(byte[] bytes) {
        Size s = NativeSources.of(List.of()).ask(Size.class, "texture_size", UiBytes.copyOf(bytes));
        return s == null ? null : new int[]{s.width(), s.height()};
    }

    @WireList
    private record Size(int width, int height) {
    }
}
