package com.openmason.engine.format.omui;

import com.openmason.engine.format.omui.io.NativeAuthor;
import com.openmason.engine.format.omui.UiSpriteSheet.Sprite;

import java.util.List;
import java.util.Set;

/**
 * Geometry checks of a sprite sheet against the texture it actually resolves to (#294). A
 * texture can be resized in the Texture Editor after its regions were authored; the regions are
 * then revalidated here instead of being sampled out of bounds.
 *
 * <p>What a runtime does with the result: a sprite whose region (or any frame) leaves the texture
 * is {@linkplain Check#drawable not drawn}; a sprite whose slice no longer fits its region is
 * drawn without slicing (stretched), never with overlapping or negative patches.
 */
public final class UiSpriteSheets {

    private UiSpriteSheets() {
    }

    /**
     * @param regionInvalid sprites whose rect or a frame lies outside the texture
     * @param sliceInvalid  sprites whose slice insets exceed their rect
     */
    public record Check(int textureWidth, int textureHeight, Set<String> regionInvalid, Set<String> sliceInvalid,
                        List<UiDiagnostic> diagnostics) {
        public Check {
            regionInvalid = Set.copyOf(regionInvalid);
            sliceInvalid = Set.copyOf(sliceInvalid);
            diagnostics = List.copyOf(diagnostics);
        }

        public boolean drawable(String sprite) {
            return !regionInvalid.contains(sprite);
        }

        public boolean sliceUsable(String sprite) {
            return !sliceInvalid.contains(sprite) && !regionInvalid.contains(sprite);
        }

        public boolean ok() {
            return regionInvalid.isEmpty() && sliceInvalid.isEmpty();
        }
    }

    /**
     * Checks every region of {@code sheet} against a {@code texW × texH} texture.
     *
     * @param entry what the findings are about (the sheet's dependency id or file)
     */
    public static Check check(UiSpriteSheet sheet, int texW, int texH, String entry) {
        return NativeAuthor.ask(Check.class, "sprites_check", sheet, texW, texH, entry);
    }

    /** Why the slice of {@code s} does not fit its region, or null. */
    public static String sliceProblem(Sprite s) {
        return NativeAuthor.ask(String.class, "slice_problem", s);
    }
}
