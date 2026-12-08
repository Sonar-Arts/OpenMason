package com.openmason.engine.rendering.water;

import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;

/**
 * The water's look: the Java mirror of {@code cx_water_settings} ({@code cenda/render.h}, where every field is
 * documented). All of it is data the host owns; the engine's defaults come from the native side
 * ({@link com.openmason.engine.rendering.CendaRender#waterDefaults()}). Colours are in the scene's working space.
 * Marshalling only: the pass itself validates ({@code cx_water_set_settings}).
 */
public final class WaterSettings {

    /** {@code CX_WATER_MAX_WAVES}. */
    public static final int MAX_WAVES = 8;
    /** {@code sizeof(cx_water_settings)}. */
    public static final long BYTES = 4 + MAX_WAVES * 20L + 29 * 4;

    /** One directional sine wave: unit direction on the ground plane, radians per block, blocks, radians per second. */
    public record Wave(float dirX, float dirZ, float wavenumber, float amplitude, float speed) {
    }

    public Wave[] waves = new Wave[0];
    public final float[] absorption = new float[3];
    public final float[] scatterColor = new float[3];
    public float scatterDensity;
    public float scatterSun;
    public float ior;
    public float roughness;
    public float farRoughness;
    public float sunSpecular;
    public float refractionStrength;
    public float reflectionStrength;
    public int ssrSteps;
    public float ssrDistance;
    public float detailScale;
    public float detailStrength;
    public float detailSpeed;
    public float detailFade;
    public final float[] foamColor = new float[3];
    public float foamDepth;
    public float foamStrength;
    public float causticsStrength;
    public float causticsScale;
    public float causticsDepth;
    public float patternPeriod;

    private static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    private static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;

    /** Writes the struct into {@code out} (at least {@link #BYTES}). */
    public void writeTo(MemorySegment out) {
        if (waves.length > MAX_WAVES) {
            throw new IllegalArgumentException("at most " + MAX_WAVES + " waves, got " + waves.length);
        }
        out.asSlice(0, BYTES).fill((byte) 0);
        long at = 0;
        out.set(I32, at, waves.length);
        at += 4;
        for (int i = 0; i < MAX_WAVES; i++, at += 20) {
            if (i >= waves.length) continue;
            Wave w = waves[i];
            out.set(F32, at, w.dirX());
            out.set(F32, at + 4, w.dirZ());
            out.set(F32, at + 8, w.wavenumber());
            out.set(F32, at + 12, w.amplitude());
            out.set(F32, at + 16, w.speed());
        }
        at = put3(out, at, absorption);
        at = put3(out, at, scatterColor);
        for (float v : new float[] {scatterDensity, scatterSun, ior, roughness, farRoughness, sunSpecular,
                refractionStrength, reflectionStrength}) {
            out.set(F32, at, v);
            at += 4;
        }
        out.set(I32, at, ssrSteps);
        at += 4;
        for (float v : new float[] {ssrDistance, detailScale, detailStrength, detailSpeed, detailFade}) {
            out.set(F32, at, v);
            at += 4;
        }
        at = put3(out, at, foamColor);
        for (float v : new float[] {foamDepth, foamStrength, causticsStrength, causticsScale, causticsDepth,
                patternPeriod}) {
            out.set(F32, at, v);
            at += 4;
        }
        if (at != BYTES) throw new IllegalStateException("cx_water_settings layout drifted: " + at);
    }

    /** Reads the struct from {@code in}. */
    public static WaterSettings readFrom(MemorySegment in) {
        WaterSettings s = new WaterSettings();
        long at = 0;
        int count = Math.clamp(in.get(I32, at), 0, MAX_WAVES);
        at += 4;
        s.waves = new Wave[count];
        for (int i = 0; i < MAX_WAVES; i++, at += 20) {
            if (i >= count) continue;
            s.waves[i] = new Wave(in.get(F32, at), in.get(F32, at + 4), in.get(F32, at + 8), in.get(F32, at + 12),
                in.get(F32, at + 16));
        }
        at = get3(in, at, s.absorption);
        at = get3(in, at, s.scatterColor);
        s.scatterDensity = in.get(F32, at);
        s.scatterSun = in.get(F32, at + 4);
        s.ior = in.get(F32, at + 8);
        s.roughness = in.get(F32, at + 12);
        s.farRoughness = in.get(F32, at + 16);
        s.sunSpecular = in.get(F32, at + 20);
        s.refractionStrength = in.get(F32, at + 24);
        s.reflectionStrength = in.get(F32, at + 28);
        s.ssrSteps = in.get(I32, at + 32);
        s.ssrDistance = in.get(F32, at + 36);
        s.detailScale = in.get(F32, at + 40);
        s.detailStrength = in.get(F32, at + 44);
        s.detailSpeed = in.get(F32, at + 48);
        s.detailFade = in.get(F32, at + 52);
        at += 56;
        at = get3(in, at, s.foamColor);
        s.foamDepth = in.get(F32, at);
        s.foamStrength = in.get(F32, at + 4);
        s.causticsStrength = in.get(F32, at + 8);
        s.causticsScale = in.get(F32, at + 12);
        s.causticsDepth = in.get(F32, at + 16);
        s.patternPeriod = in.get(F32, at + 20);
        return s;
    }

    private static long put3(MemorySegment out, long at, float[] v) {
        for (int i = 0; i < 3; i++) out.set(F32, at + i * 4L, v[i]);
        return at + 12;
    }

    private static long get3(MemorySegment in, long at, float[] v) {
        for (int i = 0; i < 3; i++) v[i] = in.get(F32, at + i * 4L);
        return at + 12;
    }
}
