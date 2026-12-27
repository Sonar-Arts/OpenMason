package com.openmason.engine.ui.runtime.anim;

import com.openmason.engine.format.omui.UiStyleProperties;
import com.openmason.engine.format.omui.UiAnimationClip;
import com.openmason.engine.format.omui.UiValue;
import com.openmason.engine.ui.runtime.style.StyleValues;
import com.openmason.engine.ui.runtime.widget.PropertyDescriptor;
import com.openmason.engine.ui.runtime.widget.WidgetDescriptor;

import java.util.List;

/**
 * How the values of an animated property blend, for the editor's timeline; the runtime's sampler is native and follows
 * the same rules (docs/ui-program/ui-animation.md). Numbers lerp, colours lerp each straight-alpha ARGB byte,
 * {@code visibility} shows the visible end for the whole transition, everything else switches at the end of its segment.
 *
 * @param target binding-target syntax: {@code style:opacity}, {@code prop:text}
 */
public record AnimProperty(String target, Interp interp) {

    public enum Interp { NUMBER, INTEGER, LENGTH, OPACITY, COLOR, VISIBILITY, DISCRETE }

    public static final String STYLE = "style:";
    public static final String PROP = "prop:";

    public boolean isStyle() {
        return target.startsWith(STYLE);
    }

    /** The property name without its {@code style:}/{@code prop:} prefix. */
    public String name() {
        return target.substring(target.indexOf(':') + 1);
    }

    /** True when values of this channel blend (everything but {@link Interp#DISCRETE}). */
    public boolean interpolates() {
        return interp != Interp.DISCRETE;
    }

    /** @return the style channel, or null for an unknown or custom property */
    public static AnimProperty style(String property) {
        UiStyleProperties.Spec spec = UiStyleProperties.spec(property);
        if (spec == null) {
            return null;
        }
        Interp interp = switch (spec.kind()) {
            case LENGTH, LENGTH_NO_AUTO -> Interp.LENGTH;
            case NUMBER -> "-sb-layer".equals(property) ? Interp.DISCRETE : Interp.NUMBER;
            case UNIT_INTERVAL -> Interp.OPACITY;
            case COLOR -> Interp.COLOR;
            case KEYWORD -> "visibility".equals(property) ? Interp.VISIBILITY : Interp.DISCRETE;
            case ASSET, STRING, NAME -> Interp.DISCRETE;
        };
        return new AnimProperty(STYLE + property, interp);
    }

    /** @return the widget-property channel, or null when {@code widget} has no such property */
    public static AnimProperty prop(String name, WidgetDescriptor widget) {
        PropertyDescriptor p = widget.property(name);
        if (p == null) {
            return null;
        }
        Interp interp = switch (p.type()) {
            case NUMBER -> Interp.NUMBER;
            case INT -> Interp.INTEGER;
            case COLOR -> Interp.COLOR;
            default -> Interp.DISCRETE;
        };
        return new AnimProperty(PROP + name, interp);
    }

    /** Resolves a binding-target string against {@code widget}; null when it cannot be animated. */
    public static AnimProperty of(String target, WidgetDescriptor widget) {
        if (target.startsWith(STYLE)) {
            return style(target.substring(STYLE.length()));
        }
        if (target.startsWith(PROP)) {
            return prop(target.substring(PROP.length()), widget);
        }
        return null;
    }

    // ── interpolation ───────────────────────────────────────────────────────

    /**
     * {@code from → to} at eased fraction {@code f}. {@code f >= 1} is exactly {@code to}; a
     * {@code null} end means "nothing set" and is replaced by a neutral value of the other end.
     */
    public UiValue mix(UiValue from, UiValue to, float f) {
        if (from == null) {
            from = neutral(to);
        }
        if (to == null) {
            to = neutral(from);
        }
        if (f >= 1f) {
            return to;
        }
        if (f <= 0f) {
            return from;
        }
        return switch (interp) {
            case NUMBER, OPACITY -> from instanceof UiValue.Num a && to instanceof UiValue.Num b
                ? UiValue.of(lerp(a.value(), b.value(), f)) : from;
            case INTEGER -> from instanceof UiValue.Num a && to instanceof UiValue.Num b
                ? UiValue.of(Math.floor(lerp(a.value(), b.value(), f))) : from;
            case LENGTH -> length(from, to, f);
            case COLOR -> isColor(from) && isColor(to) ? color(from, to, f) : from;
            case VISIBILITY -> "visible".equals(StyleValues.keyword(from, "visible"))
                || "visible".equals(StyleValues.keyword(to, "visible")) ? UiValue.of("visible") : from;
            case DISCRETE -> from;
        };
    }

    /** The value something unset animates from or to: identity transforms, full opacity, clear colour. */
    public UiValue neutral(UiValue other) {
        String n = name();
        return switch (interp) {
            case OPACITY -> UiValue.of(1);
            case NUMBER, INTEGER -> UiValue.of("scale".equals(n) ? 1 : 0);
            case LENGTH -> other instanceof UiValue.Str s && s.value().endsWith("%") ? UiValue.of("0%") : UiValue.of(0);
            case COLOR -> isColor(other) ? transparent(other) : UiValue.of("#00000000");
            case VISIBILITY -> UiValue.of("visible");
            case DISCRETE -> other == null ? UiValue.NULL : other;
        };
    }

    // ── additive composition (#301) ─────────────────────────────────────────

    private static double lerp(double a, double b, float f) {
        return a + (b - a) * f;
    }

    private static UiValue length(UiValue from, UiValue to, float f) {
        if (from instanceof UiValue.Num a && to instanceof UiValue.Num b) {
            return UiValue.of(lerp(a.value(), b.value(), f));
        }
        StyleValues.Length a = StyleValues.length(from);
        StyleValues.Length b = StyleValues.length(to);
        if (a.kind() == StyleValues.Length.Kind.PERCENT && b.kind() == StyleValues.Length.Kind.PERCENT) {
            return UiValue.of(percent(lerp(a.value(), b.value(), f)));
        }
        if (a.kind() == StyleValues.Length.Kind.DEVICE && b.kind() == StyleValues.Length.Kind.DEVICE) {
            double v = Math.round(lerp(a.value(), b.value(), f) * 1e4) / 1e4;
            return UiValue.of((v == Math.rint(v) ? String.valueOf((long) v) : String.valueOf(v)) + "dpx");
        }
        return from; // auto or mixed units: discrete
    }

    private static String percent(double v) {
        double r = Math.round(v * 1e4) / 1e4;
        return (r == Math.rint(r) ? String.valueOf((long) r) : String.valueOf(r)) + "%";
    }

    static boolean isColor(UiValue v) {
        return v instanceof UiValue.Str s && s.value().startsWith("#");
    }

    private static UiValue color(UiValue from, UiValue to, float f) {
        int ca = StyleValues.color(from, 0);
        int cb = StyleValues.color(to, 0);
        int argb = 0;
        for (int shift = 0; shift < 32; shift += 8) {
            int x = (ca >>> shift) & 0xFF;
            int y = (cb >>> shift) & 0xFF;
            argb |= (Math.round(x + (y - x) * f) & 0xFF) << shift;
        }
        return hex(argb);
    }

    private static UiValue transparent(UiValue color) {
        return hex(StyleValues.color(color, 0) & 0x00FFFFFF);
    }

    private static final char[] HEX = "0123456789ABCDEF".toCharArray();
    /** R, G, B, A byte positions in ARGB. */
    private static final int[] HEX_SHIFTS = {16, 8, 0, 24};

    /** {@code #RRGGBBAA} without {@code String.format} (sampled every frame of a colour animation). */
    static UiValue hex(int argb) {
        char[] c = new char[9];
        c[0] = '#';
        for (int i = 0; i < 4; i++) {
            int b = (argb >>> HEX_SHIFTS[i]) & 0xFF;
            c[1 + i * 2] = HEX[b >>> 4];
            c[2 + i * 2] = HEX[b & 0xF];
        }
        return UiValue.of(new String(c));
    }

    /** The value a key track of this channel shows at clip time {@code t}, exactly as playback samples it. */
    public UiValue sample(List<UiAnimationClip.AnimKey> keys, double t) {
        if (keys.isEmpty() || t <= keys.getFirst().time()) {
            return keys.isEmpty() ? null : keys.getFirst().value();
        }
        for (int i = 0; i < keys.size() - 1; i++) {
            UiAnimationClip.AnimKey a = keys.get(i);
            UiAnimationClip.AnimKey b = keys.get(i + 1);
            if (t < b.time()) { // key times increase strictly
                return mix(a.value(), b.value(), a.ease((float) ((t - a.time()) / (b.time() - a.time()))));
            }
        }
        return keys.getLast().value();
    }
}
