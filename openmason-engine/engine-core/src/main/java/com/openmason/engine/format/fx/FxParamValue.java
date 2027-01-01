package com.openmason.engine.format.fx;

import java.util.List;

/**
 * What an {@link FxDef} sets a parameter to: one number, a vector of three or a colour of four (r, g, b, a in 0..1). Which of them the
 * parameter is depends on the FX, so whoever applies it checks that.
 */
public record FxParamValue(List<Float> components) {

    public FxParamValue {
        components = List.copyOf(components);
        int n = components.size();
        if (n != 1 && n != 3 && n != 4) throw new IllegalArgumentException("an FX parameter value has 1, 3 or 4 components, got " + n);
    }

    public static FxParamValue scalar(float value) {
        return new FxParamValue(List.of(value));
    }

    public static FxParamValue vector(float x, float y, float z) {
        return new FxParamValue(List.of(x, y, z));
    }

    public int size() {
        return components.size();
    }

    public boolean isScalar() {
        return components.size() == 1;
    }

    public boolean isVector() {
        return components.size() == 3;
    }

    public boolean isColor() {
        return components.size() == 4;
    }

    /** Component {@code i}, or 0 past the end. */
    public float get(int i) {
        return i < components.size() ? components.get(i) : 0f;
    }
}
