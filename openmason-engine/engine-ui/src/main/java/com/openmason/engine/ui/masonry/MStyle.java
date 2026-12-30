package com.openmason.engine.ui.masonry;

/**
 * The house palette and sizes for what a game paints itself. Constants only. The engine's own
 * looks have theirs natively (cenda, native/paint/src/ui_looks.cpp).
 *
 * Colors use ARGB ordering (0xAARRGGBB).
 */
public final class MStyle {

    private MStyle() {}

    // ─────────────────────────────────────────────── Text
    public static final int TEXT_PRIMARY   = 0xFFF7F7F2;
    public static final int TEXT_SHADOW    = 0xFF1A1A1A;
    public static final int TEXT_SECONDARY = 0xFFB8B8B0;
    public static final int TEXT_ACCENT    = 0xFFFFCC55;
    public static final int TEXT_DISABLED  = 0xFF787878;
    public static final int TEXT_ERROR     = 0xFFFF6464;

    // ─────────────────────────────────────────────── Overlays
    public static final int OVERLAY_DEEP = 0xCC000000;

    // ─────────────────────────────────────────────── Panels (stone look)
    public static final int PANEL_FILL        = 0xFF6B6B6B;
    public static final int PANEL_FILL_DEEP   = 0xFF4E4E4E;
    /** Translucent fill of the container screens (inventory, workbench, furnace, character sheet). */
    public static final int PANEL_FILL_TRANS  = 0xBF6B6B6B;
    public static final int PANEL_HIGHLIGHT   = 0x38FFFFFF;
    public static final int PANEL_SHADOW      = 0x55000000;
    public static final int PANEL_DROP_SHADOW = 0x66000000;
    public static final int PANEL_BORDER      = 0xFF1F1F1F;
    public static final int PANEL_NOISE_DARK  = 0x38000000;
    public static final int PANEL_NOISE_LIGHT = 0x22FFFFFF;
    public static final float PANEL_RADIUS    = 4f;

    // ─────────────────────────────────────────────── Buttons (darker stone look)
    public static final int BUTTON_FILL       = 0xFF4C4C4C;
    public static final int BUTTON_FILL_HI    = 0xFF626680;
    public static final int BUTTON_FILL_DIS   = 0xFF333333;
    public static final int BUTTON_BORDER     = 0xFF141414;
    public static final int BUTTON_HIGHLIGHT  = 0x3CFFFFFF;
    public static final int BUTTON_SHADOW     = 0x60000000;
    public static final int BUTTON_DROP_SHADOW= 0x70000000;
    public static final int BUTTON_NOISE_DARK = 0x38000000;
    public static final int BUTTON_NOISE_LIGHT= 0x1CFFFFFF;
    public static final float BUTTON_RADIUS   = 3f;

    // ─────────────────────────────────────────────── Dropdowns
    public static final int DROPDOWN_FILL         = 0xFF2E2E2E;
    public static final int DROPDOWN_ITEM_CURRENT = 0xFF3C5090;

    // ─────────────────────────────────────────────── Sliders
    public static final int SLIDER_TRACK      = 0xFF1E1E1E;
    public static final int SLIDER_FILL       = 0xFF6A82C8;

    // ─────────────────────────────────────────────── List rows
    /** Row the cursor is on (list rows inside HUD frames and menus). */
    public static final int ROW_CURRENT     = DROPDOWN_ITEM_CURRENT;
    /** Row whose submenu is open: the cursor has moved on but the path stays marked. */
    public static final int ROW_HELD        = 0x663C5090;

    // ─────────────────────────────────────────────── Gauges
    public static final int GAUGE_TRACK   = SLIDER_TRACK;
    public static final int GAUGE_OUTLINE = BUTTON_BORDER;
    /** Pale trail a gauge leaves behind a sudden drop. */
    public static final int GAUGE_GHOST   = 0xFFF4F0E0;
    /** Health-style ramp: comfortable / getting low / critical. */
    public static final int VITAL_OK   = 0xFF5EC46A;
    public static final int VITAL_WARN = 0xFFF2B33D;
    public static final int VITAL_CRIT = 0xFFE5484D;

    // ─────────────────────────────────────────────── Text drawn straight over the scene
    public static final int TEXT_WARN    = 0xFFFFB45A;
    /** Outline for words with no frame behind them (floating numbers, prompts): legibility, not decoration. */
    public static final int OUTLINE_DARK = 0xF0101010;

    // ─────────────────────────────────────────────── Default font sizes
    public static final float FONT_TITLE    = 36f;
    public static final float FONT_BUTTON   = 20f;
    public static final float FONT_ITEM     = 18f;
    public static final float FONT_META     = 14f;
    public static final float FONT_CAPTION  = 12f;
}
