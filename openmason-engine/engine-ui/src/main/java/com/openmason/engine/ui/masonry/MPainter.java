package com.openmason.engine.ui.masonry;

import com.openmason.engine.ui.paint.Canvas;
import com.openmason.engine.ui.paint.Font;
import com.openmason.engine.ui.paint.Image;
import com.openmason.engine.ui.paint.Looks;
import com.openmason.engine.ui.paint.Paint;
import com.openmason.engine.ui.paint.PaintMode;
import com.openmason.engine.ui.paint.RRect;
import com.openmason.engine.ui.paint.Rect;

/**
 * The engine's house style for a game that paints on a canvas itself: every method is one native call
 * ({@link Looks} or the {@link Canvas}'s own). A game's own shapes live in the game and reach documents
 * through its {@code ui.theme} entries (#384).
 *
 * <p>Text drawn and measured here shows a typographic character the typeface has no glyph for as an
 * ASCII stand-in rather than as a tofu box.
 */
public final class MPainter {

    private MPainter() {}

    // ─────────────────────────────────────────────── Rectangles

    public static void fillRect(Canvas canvas, float x, float y, float w, float h, int color) {
        canvas.drawRect(Rect.makeXYWH(x, y, w, h), new Paint().setColor(color));
    }

    public static void fillRoundedRect(Canvas canvas, float x, float y, float w, float h, float r, int color) {
        canvas.drawRRect(RRect.makeXYWH(x, y, w, h, r), new Paint().setColor(color));
    }

    public static void strokeRect(Canvas canvas, float x, float y, float w, float h, int color, float width) {
        canvas.drawRect(Rect.makeXYWH(x, y, w, h), stroke(color, width));
    }

    /**
     * Anti-aliased rounded-rect outline, inset half a stroke so the line sits
     * fully inside the given bounds (the same convention as the stone-surface
     * border).
     */
    public static void strokeRoundedRect(Canvas canvas, float x, float y, float w, float h,
                                         float r, int color, float width) {
        float half = width / 2f;
        canvas.drawRRect(RRect.makeXYWH(x + half, y + half, w - width, h - width, r), stroke(color, width));
    }

    private static Paint stroke(int color, float width) {
        return new Paint().setColor(color).setMode(PaintMode.STROKE).setStrokeWidth(width);
    }

    // ─────────────────────────────────────────────── Stone

    /**
     * Stone-look panel: drop shadow → rounded gray fill → procedural noise →
     * inner bevel (top/left highlight, bottom/right shadow) → 1.5px dark
     * border. Noise is deterministic so the same rect always gets the same
     * pattern.
     */
    public static void stoneSurface(Canvas canvas, float x, float y, float w, float h,
                                    float radius, int fill, int border, int highlight,
                                    int shadow, int dropShadow, int noiseDark, int noiseLight) {
        Looks.stone(canvas, x, y, w, h, radius, fill, border, highlight, shadow, dropShadow, noiseDark, noiseLight);
    }

    public static void panel(Canvas canvas, float x, float y, float w, float h) {
        stoneSurface(canvas, x, y, w, h, MStyle.PANEL_RADIUS,
                MStyle.PANEL_FILL, MStyle.PANEL_BORDER,
                MStyle.PANEL_HIGHLIGHT, MStyle.PANEL_SHADOW, MStyle.PANEL_DROP_SHADOW,
                MStyle.PANEL_NOISE_DARK, MStyle.PANEL_NOISE_LIGHT);
    }

    /**
     * HUD-weight frame for chrome drawn over the 3D scene: the stone panel's construction (drop
     * shadow, bevel, speckle, near-black border) on a darker translucent fill.
     * {@code accent} (0 = none) adds a 2px hairline along the inside of the top edge: a per-context
     * tint (an encounter's colour, a faction) without repainting the frame. {@code alpha} fades the
     * whole frame for slide/fade transitions.
     */
    public static void hudFrame(Canvas canvas, float x, float y, float w, float h, int accent, float alpha) {
        if (canvas != null) Looks.hudFrame(canvas, x, y, w, h, accent, alpha);
    }

    public static void hudFrame(Canvas canvas, float x, float y, float w, float h) {
        hudFrame(canvas, x, y, w, h, 0, 1f);
    }

    /** Veil for a frame that is on screen but not interactive; same rounded shape, inside the border. */
    public static void hudVeil(Canvas canvas, float x, float y, float w, float h, float amount) {
        if (canvas != null) Looks.hudVeil(canvas, x, y, w, h, amount);
    }

    // ─────────────────────────────────────────────── Circles

    public static void fillCircle(Canvas canvas, float cx, float cy, float radius, int color) {
        if (canvas == null || radius <= 0f || (color & 0xFF000000) == 0) return;
        canvas.drawCircle(cx, cy, radius, new Paint().setColor(color));
    }

    public static void strokeCircle(Canvas canvas, float cx, float cy, float radius, int color, float width) {
        if (canvas == null || radius <= 0f || width <= 0f || (color & 0xFF000000) == 0) return;
        canvas.drawCircle(cx, cy, radius, stroke(color, width));
    }

    // ─────────────────────────────────────────────── Images

    /**
     * Draw an {@link Image} into the rect {@code (x, y, w, h)}.
     * Uses nearest-neighbour sampling so pixel-art textures (the SBT/OMT
     * assets that feed MasonryUI) stay crisp under integer scaling.
     */
    public static void drawImage(Canvas canvas, Image image, float x, float y, float w, float h) {
        if (canvas == null || image == null || w <= 0f || h <= 0f) return;
        canvas.drawImageRect(image, Rect.makeXYWH(x, y, w, h), new Paint());
    }

    // ─────────────────────────────────────────────── Text

    /**
     * The width of {@code text} as {@link #drawString} paints it, the ASCII stand-ins included: a label with
     * an unsupported character still centres on the width it occupies. 0 without a font or text.
     */
    public static float measureWidth(Font font, String text) {
        return blank(font, text) ? 0f : Looks.labelWidth(font, text);
    }

    public static void drawString(Canvas canvas, String text, float x, float y, Font font, int color) {
        if (blank(font, text)) return;
        Looks.label(canvas, text, x, y, font, color, 0, Looks.Effect.PLAIN, 0, 0f);
    }

    public static void drawCenteredString(Canvas canvas, String text, float cx, float y, Font font, int color) {
        if (blank(font, text)) return;
        Looks.label(canvas, text, cx, y, font, color, 1, Looks.Effect.PLAIN, 0, 0f);
    }

    /**
     * Draws text with a soft two-layer drop shadow — a faint 2px-offset halo
     * beneath a crisp 1px shadow. Gives button/panel labels a subtle
     * depth without needing an actual blur filter.
     */
    public static void drawStringWithShadow(Canvas canvas, String text, float x, float y,
                                            Font font, int color, int shadow) {
        if (blank(font, text)) return;
        Looks.label(canvas, text, x, y, font, color, 0, Looks.Effect.SHADOW, shadow, 0f);
    }

    /** Horizontal anchoring of a line of text relative to the x it is given. */
    public enum Align { LEFT, CENTER, RIGHT }

    /**
     * Shadowed text with alignment, in the house style. The shadow follows
     * the text colour's own alpha, so fading a label fades its shadow with it instead of leaving a
     * dark ghost behind.
     */
    public static void drawText(Canvas canvas, String text, float x, float y, Font font, int color, Align align) {
        if (canvas == null || blank(font, text)) return;
        Looks.label(canvas, text, x, y, font, color, side(align), Looks.Effect.HOUSE, 0, 0f);
    }

    /**
     * Text with a dark outline, for words drawn straight over the scene with no frame behind them
     * (floating numbers, prompts). One rule for every such word: a stroked pass under the fill.
     */
    public static void drawTextOutlined(Canvas canvas, String text, float x, float y, Font font, int color,
                                        Align align, float outlineWidth) {
        if (canvas == null || blank(font, text)) return;
        Looks.label(canvas, text, x, y, font, color, side(align), Looks.Effect.OUTLINE, 0, outlineWidth);
    }

    private static boolean blank(Font font, String text) {
        return font == null || text == null || text.isEmpty();
    }

    private static int side(Align align) {
        return align == null ? 0 : align.ordinal();
    }

    /** Baseline that vertically centres a line of {@code fontPx} text on {@code centreY}. */
    public static float baselineFor(float centreY, float fontPx) {
        return centreY + fontPx * 0.36f;
    }
}
