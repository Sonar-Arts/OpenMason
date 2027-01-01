package com.openmason.engine.ui.masonry;

import com.openmason.engine.ui.paint.Canvas;
import com.openmason.engine.ui.paint.Looks;

/**
 * The engine's vector symbols: real icons, never font glyphs, because UI fonts lack most symbol code
 * points and would show a tofu box. Documents name them {@code -sb-symbol: chevron-up}. In the order of
 * {@code MP_CHEVRON_UP} .. in mason/paint.h.
 */
public enum MSymbol {
    CHEVRON_UP, CHEVRON_DOWN, CHEVRON_LEFT, CHEVRON_RIGHT,
    PLUS, MINUS, CROSS, CHECK,
    GEAR, MAGNIFIER, WARNING, INFO,
    STAR, LOCK, PLAY, PAUSE,
    /** Solid block arrows: direction prompts, where a chevron is too light to read at a glance. */
    ARROW_UP, ARROW_DOWN, ARROW_LEFT, ARROW_RIGHT,
    /** Pointing hand (points right): the list cursor of a keyboard/gamepad-driven menu. */
    HAND_POINT;

    /** Draws this symbol centred in the box {@code (x, y, w, h)}; nothing for an empty box or a transparent colour. */
    public void draw(Canvas canvas, float x, float y, float w, float h, int color) {
        if (canvas != null) Looks.symbol(canvas, ordinal(), x, y, w, h, color);
    }

    /** Draws the symbol over a 1px-offset shadow pass, level with the shadowed labels beside it. */
    public void drawWithShadow(Canvas canvas, float x, float y, float w, float h,
                               int color, int shadow) {
        draw(canvas, x + 1f, y + 1f, w, h, shadow);
        draw(canvas, x, y, w, h, color);
    }
}
