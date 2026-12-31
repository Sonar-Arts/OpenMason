package com.openmason.engine.rendering.particles;

/**
 * A typed, named input of an {@link FxSystem}: the game drives "rain at 0.7" or "debris tinted like stone" through
 * {@link FxInstance#setParam} without editing the asset.
 *
 * @param name unique within the system
 * @param x    default: the number, vector X or colour red (0..1)
 * @param y    default vector Y / green
 * @param z    default vector Z / blue
 * @param w    default alpha (colours)
 */
public record FxParameter(String name, Type type, float x, float y, float z, float w) {

    /** In the order of {@code MFX_PARAMETER_*}. */
    public enum Type {
        /** One number (intensity, scale). */
        FLOAT,
        /** Three numbers (direction, offset, wind). */
        VECTOR,
        /** RGBA 0..1 (tint). */
        COLOR
    }
}
