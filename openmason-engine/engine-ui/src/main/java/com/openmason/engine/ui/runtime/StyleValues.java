package com.openmason.engine.ui.runtime;

import com.openmason.engine.ui.data.UiValue;

/** Style values a draw provider reads itself. */
public final class StyleValues {

    private StyleValues() {
    }

    /** {@code #RRGGBB} or {@code #RRGGBBAA} to ARGB; {@code fallback} otherwise. */
    public static int color(UiValue v, int fallback) {
        if (!(v instanceof UiValue.Str s) || !s.value().startsWith("#")) {
            return fallback;
        }
        String hex = s.value().substring(1);
        try {
            if (hex.length() == 6) {
                return 0xFF000000 | Integer.parseUnsignedInt(hex, 16);
            }
            if (hex.length() == 8) {
                int rgba = Integer.parseUnsignedInt(hex, 16);
                return rgba >>> 8 | rgba << 24;
            }
        } catch (NumberFormatException e) {
            return fallback;
        }
        return fallback;
    }
}
