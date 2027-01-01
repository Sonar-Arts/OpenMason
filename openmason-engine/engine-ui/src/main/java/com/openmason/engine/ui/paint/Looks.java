package com.openmason.engine.ui.paint;

import com.openmason.engine.ui.abi.PaintAbi;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.ref.Reference;

/**
 * What the engine's own style draws with (mason/paint.h, "Looks"), one native call each. Documents paint with the same functions. Boxes are
 * {@code (x, y, w, h)}, colours unpremultiplied {@code 0xAARRGGBB}, lengths device pixels.
 */
public final class Looks {

    /** How {@link #label} sets a text off from what is behind it. */
    public enum Effect {
        PLAIN,
        /** Two passes down-right, in the house colour; they fade with the text. */
        HOUSE,
        /** The same two passes in a given colour. */
        SHADOW,
        /** A dark outline, for words over the scene. */
        OUTLINE
    }

    public enum ButtonState { NORMAL, LIT, DISABLED }

    /**
     * A small pill with a text, a dot before it and a dimmer text behind it.
     *
     * @param scale    of text and gaps; the font has the size {@code fontSize * scale}
     * @param outlined {@code outline} colours rim and text on a dark fill, instead of {@code fill} and {@code ink}
     * @param dot      transparent: none
     */
    public record Badge(float x, float y, float width, float height, float scale, float fontSize, int fill, int ink,
                        boolean outlined, int outline, int dot) {

        private MemorySegment write(MemorySegment to) {
            float[] lengths = {x, y, width, height, scale, fontSize};
            MemorySegment.copy(lengths, 0, to, Mp.F32, 0, lengths.length);
            int[] rest = {fill, ink, outline, dot, outlined ? 1 : 0};
            MemorySegment.copy(rest, 0, to, Mp.I32, lengths.length * 4L, rest.length);
            return to;
        }
    }

    private Looks() {
    }

    // ── surfaces ────────────────────────────────────────────────────────────

    /** Beveled, speckled stone; a colour without alpha is left out. The speckles of a box are always at the same places. */
    public static void stone(Canvas canvas, float x, float y, float w, float h, float radius, int fill, int border, int highlight,
                             int shadow, int dropShadow, int noiseDark, int noiseLight) {
        Scratch s = Scratch.get();
        MemorySegment box = s.four(0, x, y, w, h);
        MemorySegment colors = s.floats.asSlice(16);
        colors.setAtIndex(Mp.I32, 0, fill);
        colors.setAtIndex(Mp.I32, 1, border);
        colors.setAtIndex(Mp.I32, 2, highlight);
        colors.setAtIndex(Mp.I32, 3, shadow);
        colors.setAtIndex(Mp.I32, 4, dropShadow);
        colors.setAtIndex(Mp.I32, 5, noiseDark);
        colors.setAtIndex(Mp.I32, 6, noiseLight);
        PaintAbi.mp_draw_stone(canvas.surfaceAddress(), box, radius, colors);
    }

    public static void hudFrame(Canvas canvas, float x, float y, float w, float h, int accent, float alpha) {
        MemorySegment box = Scratch.get().four(0, x, y, w, h);
        PaintAbi.mp_draw_hud_frame(canvas.surfaceAddress(), box, accent, alpha);
    }

    public static void hudVeil(Canvas canvas, float x, float y, float w, float h, float amount) {
        MemorySegment box = Scratch.get().four(0, x, y, w, h);
        PaintAbi.mp_draw_hud_veil(canvas.surfaceAddress(), box, amount);
    }

    // ── symbols and text ────────────────────────────────────────────────────

    /** @param symbol {@code MP_CHEVRON_UP} .. */
    public static void symbol(Canvas canvas, int symbol, float x, float y, float w, float h, int color) {
        MemorySegment box = Scratch.get().four(0, x, y, w, h);
        PaintAbi.mp_draw_symbol(canvas.surfaceAddress(), symbol, box, color);
    }

    /**
     * One line of text. Typographic characters the font lacks are shown as ASCII.
     *
     * @param align   0 begins at {@code x}, 1 is centred on it, 2 ends there
     * @param shadow  with {@link Effect#SHADOW}
     * @param outline its width with {@link Effect#OUTLINE}
     */
    public static void label(Canvas canvas, String text, float x, float baseline, Font font, int color, int align, Effect effect,
                             int shadow, float outline) {
        Scratch s = Scratch.get();
        int length = s.text(text);
        PaintAbi.mp_draw_label(canvas.surfaceAddress(), s.text, length, x, baseline, font.address(), color, align,
            effect.ordinal(), shadow, outline);
        Reference.reachabilityFence(font);
    }

    /** The width {@link #label} takes. */
    public static float labelWidth(Font font, String text) {
        Scratch s = Scratch.get();
        int length = s.text(text);
        float width = PaintAbi.mp_label_width(font.address(), s.text, length);
        Reference.reachabilityFence(font);
        return width;
    }

    // ── small parts; without a font they are drawn without their texts ─────────

    public static void badge(Canvas canvas, Font font, Badge badge, String text, String trailing) {
        Scratch s = Scratch.get();
        int length = s.text(text);
        int behind = s.text(length, trailing);
        MemorySegment b = badge.write(s.floats);
        PaintAbi.mp_draw_badge(canvas.surfaceAddress(), NativeObject.addressOf(font), b, s.text, length, behind);
        Reference.reachabilityFence(font);
    }

    /** As wide as its texts, and never narrower than high. */
    public static float badgeWidth(Font font, Badge badge, String text, String trailing) {
        Scratch s = Scratch.get();
        int length = s.text(text);
        int behind = s.text(length, trailing);
        MemorySegment b = badge.write(s.floats);
        float width = PaintAbi.mp_badge_width(NativeObject.addressOf(font), b, s.text, length, behind);
        Reference.reachabilityFence(font);
        return width;
    }

    /** A stone button with its text in the middle. */
    public static void button(Canvas canvas, Font font, float x, float y, float w, float h, float scale, ButtonState state, String text) {
        Scratch s = Scratch.get();
        MemorySegment box = s.four(0, x, y, w, h);
        int length = s.text(text);
        PaintAbi.mp_draw_button(canvas.surfaceAddress(), NativeObject.addressOf(font), box, scale, state.ordinal(),
            s.text, length);
        Reference.reachabilityFence(font);
    }

    /** A label at the left edge and its value at the right one. */
    public static void statRow(Canvas canvas, Font font, float x, float y, float w, float h, float scale, String label, String value) {
        Scratch s = Scratch.get();
        MemorySegment box = s.four(0, x, y, w, h);
        int left = s.text(label);
        int right = s.text(left, value);
        PaintAbi.mp_draw_stat_row(canvas.surfaceAddress(), NativeObject.addressOf(font), box, scale, s.text, left, right);
        Reference.reachabilityFence(font);
    }

    // ── over the whole screen ───────────────────────────────────────────────

    /** Tinted edges, one layer over the other, as {@link #capVignettes} allows them. The arrays are read up to the shortest. */
    public static void vignettes(Canvas canvas, float w, float h, int[] colors, float[] peaks, float[] innerRadii) {
        int n = Math.min(colors.length, Math.min(peaks.length, innerRadii.length));
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment c = arena.allocateFrom(Mp.I32, colors);
            MemorySegment p = arena.allocateFrom(Mp.F32, peaks);
            MemorySegment r = arena.allocateFrom(Mp.F32, innerRadii);
            PaintAbi.mp_draw_vignettes(canvas.surfaceAddress(), w, h, c, p, r, n);
        }
    }

    /** The peak alphas scaled down together, so that the layers over each other are not too opaque either. */
    public static float[] capVignettes(float... peaks) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment p = arena.allocateFrom(Mp.F32, peaks);
            PaintAbi.mp_cap_vignettes(p, peaks.length);
            return p.toArray(Mp.F32);
        }
    }

    /** Bars at the top and bottom, {@code amount} (0..1) of {@code fraction} of the height each. */
    public static void letterbox(Canvas canvas, float w, float h, float amount, float fraction, int color) {
        PaintAbi.mp_draw_letterbox(canvas.surfaceAddress(), w, h, amount, fraction, color);
    }

    /** Of one bar, in whole pixels. */
    public static float letterboxHeight(float h, float amount, float fraction) {
        return PaintAbi.mp_letterbox_height(h, amount, fraction);
    }
}
