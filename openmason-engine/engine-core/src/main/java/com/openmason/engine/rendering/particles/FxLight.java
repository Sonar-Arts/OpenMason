package com.openmason.engine.rendering.particles;

import com.openmason.engine.rendering.particles.wire.FxWire;
import java.util.List;

/**
 * The point light an {@link FxSystem} gives off (a campfire's glow, an explosion's flash). The engine only computes
 * it; the host feeds it to its lighting ({@link FxWorld#forEachLight}).
 *
 * <p>Intensity = {@link #intensity} × the {@link #keys} curve at the instance's age × flicker × the instance's stop
 * fade × any {@link FxBinding.Target#LIGHT_INTENSITY} bindings. Keys are (seconds, multiplier) pairs, linear between
 * keys, held after the last one (end on 0 for a flash) or wrapped when {@link #loopKeys}. Flicker is smooth noise:
 * {@code 1 − flicker × noise(age × flickerHz)}, different per instance.
 *
 * @param color     {@code 0xRRGGBBAA} (alpha ignored)
 * @param intensity base intensity (host units)
 * @param radius    reach in blocks (host decides how to use it)
 * @param keys      intensity multiplier over the instance's age; empty = constant 1
 * @param loopKeys  repeat the keys with the last key's time as the period
 * @param flicker   0..1 depth of the flicker
 * @param flickerHz flicker speed
 * @param offsetX   position relative to the instance
 * @param offsetY   position relative to the instance
 * @param offsetZ   position relative to the instance
 */
public record FxLight(int color, float intensity, float radius, List<Key> keys, boolean loopKeys,
                      float flicker, float flickerHz, float offsetX, float offsetY, float offsetZ) {

    /** Intensity multiplier {@code value} at {@code time} seconds. */
    public record Key(float time, float value) {
        public Key(float time, float value) {
            this.time = time;
            this.value = value;
            FxWire.check(FxWire.Kind.LIGHT_KEY, this, FxWire::put);
        }
    }

    public FxLight(int color, float intensity, float radius, List<Key> keys, boolean loopKeys, float flicker,
                   float flickerHz, float offsetX, float offsetY, float offsetZ) {
        this.color = color; this.intensity = intensity; this.radius = radius;
        this.keys = List.copyOf(keys == null ? List.of() : keys);
        this.loopKeys = loopKeys;
        this.flicker = flicker; this.flickerHz = flickerHz;
        this.offsetX = offsetX; this.offsetY = offsetY; this.offsetZ = offsetZ;
        FxWire.check(FxWire.Kind.LIGHT, this, FxWire::put);
    }

    /** A steady light. */
    public static FxLight steady(int color, float intensity, float radius) {
        return new FxLight(color, intensity, radius, List.of(), false, 0f, 0f, 0f, 0f, 0f);
    }

    public FxLight flickering(float depth, float hz) {
        return new FxLight(color, intensity, radius, keys, loopKeys, depth, hz, offsetX, offsetY, offsetZ);
    }

    public FxLight withKeys(List<Key> curve, boolean loop) {
        return new FxLight(color, intensity, radius, curve, loop, flicker, flickerHz, offsetX, offsetY, offsetZ);
    }

    public FxLight offset(float x, float y, float z) {
        return new FxLight(color, intensity, radius, keys, loopKeys, flicker, flickerHz, x, y, z);
    }
}
