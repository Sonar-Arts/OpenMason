package com.openmason.engine.rendering.water;

import com.openmason.engine.abi.RenderAbi.cx_water_settings;
import com.openmason.engine.abi.RenderAbi.cx_water_wave;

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
    public static final long BYTES = cx_water_settings.BYTES;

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

    private static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;

    /** Writes the struct into {@code out} (at least {@link #BYTES}). */
    public void writeTo(MemorySegment out) {
        if (waves.length > MAX_WAVES) {
            throw new IllegalArgumentException("at most " + MAX_WAVES + " waves, got " + waves.length);
        }
        out.asSlice(0, BYTES).fill((byte) 0);
        cx_water_settings.set_wave_count(out, waves.length);
        long at = cx_water_settings.waves;
        for (int i = 0; i < MAX_WAVES; i++, at += cx_water_wave.BYTES) {
            if (i >= waves.length) continue;
            Wave w = waves[i];
            cx_water_wave.set_dir_x(out, at, w.dirX());
            cx_water_wave.set_dir_z(out, at, w.dirZ());
            cx_water_wave.set_wavenumber(out, at, w.wavenumber());
            cx_water_wave.set_amplitude(out, at, w.amplitude());
            cx_water_wave.set_speed(out, at, w.speed());
        }
        at = put3(out, cx_water_settings.absorption, absorption);
        at = put3(out, cx_water_settings.scatter_color, scatterColor);
        cx_water_settings.set_scatter_density(out, scatterDensity);
        at += 4;
        cx_water_settings.set_scatter_sun(out, scatterSun);
        at += 4;
        cx_water_settings.set_ior(out, ior);
        at += 4;
        cx_water_settings.set_roughness(out, roughness);
        at += 4;
        cx_water_settings.set_far_roughness(out, farRoughness);
        at += 4;
        cx_water_settings.set_sun_specular(out, sunSpecular);
        at += 4;
        cx_water_settings.set_refraction_strength(out, refractionStrength);
        at += 4;
        cx_water_settings.set_reflection_strength(out, reflectionStrength);
        at += 4;
        cx_water_settings.set_ssr_steps(out, ssrSteps);
        at += 4;
        cx_water_settings.set_ssr_distance(out, ssrDistance);
        at += 4;
        cx_water_settings.set_detail_scale(out, detailScale);
        at += 4;
        cx_water_settings.set_detail_strength(out, detailStrength);
        at += 4;
        cx_water_settings.set_detail_speed(out, detailSpeed);
        at += 4;
        cx_water_settings.set_detail_fade(out, detailFade);
        at += 4;
        at = put3(out, cx_water_settings.foam_color, foamColor);
        cx_water_settings.set_foam_depth(out, foamDepth);
        at += 4;
        cx_water_settings.set_foam_strength(out, foamStrength);
        at += 4;
        cx_water_settings.set_caustics_strength(out, causticsStrength);
        at += 4;
        cx_water_settings.set_caustics_scale(out, causticsScale);
        at += 4;
        cx_water_settings.set_caustics_depth(out, causticsDepth);
        at += 4;
        cx_water_settings.set_pattern_period(out, patternPeriod);
        at += 4;
        if (at != BYTES) throw new IllegalStateException("cx_water_settings layout drifted: " + at);
    }

    /** Reads the struct from {@code in}. */
    public static WaterSettings readFrom(MemorySegment in) {
        WaterSettings s = new WaterSettings();
        int count = Math.clamp(cx_water_settings.get_wave_count(in), 0, MAX_WAVES);
        s.waves = new Wave[count];
        for (int i = 0; i < MAX_WAVES; i++) {
            if (i >= count) continue;
            long at = cx_water_settings.waves + i * cx_water_wave.BYTES;
            s.waves[i] = new Wave(cx_water_wave.get_dir_x(in, at), cx_water_wave.get_dir_z(in, at),
                cx_water_wave.get_wavenumber(in, at), cx_water_wave.get_amplitude(in, at),
                cx_water_wave.get_speed(in, at));
        }
        get3(in, cx_water_settings.absorption, s.absorption);
        get3(in, cx_water_settings.scatter_color, s.scatterColor);
        s.scatterDensity = cx_water_settings.get_scatter_density(in);
        s.scatterSun = cx_water_settings.get_scatter_sun(in);
        s.ior = cx_water_settings.get_ior(in);
        s.roughness = cx_water_settings.get_roughness(in);
        s.farRoughness = cx_water_settings.get_far_roughness(in);
        s.sunSpecular = cx_water_settings.get_sun_specular(in);
        s.refractionStrength = cx_water_settings.get_refraction_strength(in);
        s.reflectionStrength = cx_water_settings.get_reflection_strength(in);
        s.ssrSteps = cx_water_settings.get_ssr_steps(in);
        s.ssrDistance = cx_water_settings.get_ssr_distance(in);
        s.detailScale = cx_water_settings.get_detail_scale(in);
        s.detailStrength = cx_water_settings.get_detail_strength(in);
        s.detailSpeed = cx_water_settings.get_detail_speed(in);
        s.detailFade = cx_water_settings.get_detail_fade(in);
        get3(in, cx_water_settings.foam_color, s.foamColor);
        s.foamDepth = cx_water_settings.get_foam_depth(in);
        s.foamStrength = cx_water_settings.get_foam_strength(in);
        s.causticsStrength = cx_water_settings.get_caustics_strength(in);
        s.causticsScale = cx_water_settings.get_caustics_scale(in);
        s.causticsDepth = cx_water_settings.get_caustics_depth(in);
        s.patternPeriod = cx_water_settings.get_pattern_period(in);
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
