package com.openmason.engine.ui.runtime.style;

import com.openmason.engine.format.omui.UiValue;

/** Typed reads of resolved style values (no {@code var()} left). */
public final class StyleValues {

    private StyleValues() {
    }

    /** A length: points, device pixels ({@code Ndpx}), a percentage, {@code auto}, or unset. */
    public record Length(Kind kind, float value) {
        /** {@code DEVICE}: device pixels, never multiplied by the UI scale (#299). */
        public enum Kind { UNSET, POINTS, PERCENT, AUTO, DEVICE }

        public static final Length UNSET = new Length(Kind.UNSET, Float.NaN);
        public static final Length AUTO = new Length(Kind.AUTO, Float.NaN);

        public static Length points(float v) {
            return new Length(Kind.POINTS, v);
        }

        public static Length percent(float v) {
            return new Length(Kind.PERCENT, v);
        }

        public static Length device(float v) {
            return new Length(Kind.DEVICE, v);
        }

        public boolean isSet() {
            return kind != Kind.UNSET;
        }

        /** A fixed length (points or device pixels) in device px at {@code scale}; else {@code fallback}. */
        public float px(float scale, float fallback) {
            return switch (kind) {
                case POINTS -> value * scale;
                case DEVICE -> value;
                default -> fallback;
            };
        }

        /** Points or device pixels: a size that does not depend on the parent. */
        public boolean isFixed() {
            return kind == Kind.POINTS || kind == Kind.DEVICE;
        }
    }

    /** @return the length, or {@link Length#UNSET} when {@code v} is absent or not a length */
    public static Length length(UiValue v) {
        if (v instanceof UiValue.Num n) {
            return Length.points((float) n.value());
        }
        if (v instanceof UiValue.Str s) {
            String t = s.value();
            if (t.equals("auto")) {
                return Length.AUTO;
            }
            if (t.endsWith("dpx")) {
                try {
                    return Length.device(Float.parseFloat(t.substring(0, t.length() - 3)));
                } catch (NumberFormatException e) {
                    return Length.UNSET;
                }
            }
            if (t.endsWith("%")) {
                try {
                    return Length.percent(Float.parseFloat(t.substring(0, t.length() - 1)));
                } catch (NumberFormatException e) {
                    return Length.UNSET;
                }
            }
        }
        return Length.UNSET;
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

    public static double number(UiValue v, double fallback) {
        return v instanceof UiValue.Num n ? n.value() : fallback;
    }

    public static String keyword(UiValue v, String fallback) {
        return v instanceof UiValue.Str s ? s.value() : fallback;
    }
}
