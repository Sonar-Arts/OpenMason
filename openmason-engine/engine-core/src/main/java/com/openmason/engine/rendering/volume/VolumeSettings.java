package com.openmason.engine.rendering.volume;

import com.openmason.engine.abi.RenderAbi;
import com.openmason.engine.abi.RenderAbi.cx_volume_settings;

import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;

/**
 * How the volumetrics pass bakes its light volume, marches and accumulates: the Java mirror of
 * {@code cx_volume_settings} ({@code cenda/render.h}, where every field is documented). Data the host owns; the
 * engine's defaults come from the native side ({@link com.openmason.engine.rendering.CendaRender#volumeDefaults()}).
 * Marshalling only.
 */
public final class VolumeSettings {

    /** {@code sizeof(cx_volume_settings)}. */
    public static final long BYTES = 32 * 4;
    /** {@code CX_VOLUME_MAX_CASCADES}. */
    public static final int MAX_CASCADES = RenderAbi.CX_VOLUME_MAX_CASCADES;

    public int cascadeCount;
    public final int[] lightTexels = new int[MAX_CASCADES];
    public final int[] lightLayers = new int[MAX_CASCADES];
    public final float[] lightTexel = new float[MAX_CASCADES];
    public float lightReach;
    public float skyReach;
    public float minLightSlope;
    public int bakeBudget;
    public int maxBakeSteps;
    public int divisor;
    public int interleave;
    public int maxSteps;
    public float minStep;
    public float maxStep;
    public float stepGrowth;
    public float emptyStride;
    public float maxStepDepth;
    public float minTransmittance;
    public float lowStride;
    public float localLightStep;
    public float cheapLightBelow;
    public float localSkyStep;
    public int localQuality;
    public float lodFootprint;
    public float lodDither;
    public float historyWeight;
    public float farDistance;
    public float depthTolerance;
    public float compositeDither;

    private static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    private static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;

    /** Writes the struct into {@code out} (at least {@link #BYTES}). */
    public void writeTo(MemorySegment out) {
        cx_volume_settings.set_cascade_count(out, cascadeCount);
        for (int c = 0; c < MAX_CASCADES; c++) {
            cx_volume_settings.set_light_texels(out, c, lightTexels[c]);
            cx_volume_settings.set_light_layers(out, c, lightLayers[c]);
            cx_volume_settings.set_light_texel(out, c, lightTexel[c]);
        }
        cx_volume_settings.set_light_reach(out, lightReach);
        cx_volume_settings.set_sky_reach(out, skyReach);
        cx_volume_settings.set_min_light_slope(out, minLightSlope);
        cx_volume_settings.set_bake_budget(out, bakeBudget);
        cx_volume_settings.set_max_bake_steps(out, maxBakeSteps);
        cx_volume_settings.set_divisor(out, divisor);
        cx_volume_settings.set_interleave(out, interleave);
        cx_volume_settings.set_max_steps(out, maxSteps);
        cx_volume_settings.set_min_step(out, minStep);
        cx_volume_settings.set_max_step(out, maxStep);
        cx_volume_settings.set_step_growth(out, stepGrowth);
        cx_volume_settings.set_empty_stride(out, emptyStride);
        cx_volume_settings.set_max_step_depth(out, maxStepDepth);
        cx_volume_settings.set_min_transmittance(out, minTransmittance);
        cx_volume_settings.set_low_stride(out, lowStride);
        cx_volume_settings.set_local_light_step(out, localLightStep);
        cx_volume_settings.set_cheap_light_below(out, cheapLightBelow);
        cx_volume_settings.set_local_sky_step(out, localSkyStep);
        cx_volume_settings.set_local_quality(out, localQuality);
        cx_volume_settings.set_lod_footprint(out, lodFootprint);
        cx_volume_settings.set_lod_dither(out, lodDither);
        cx_volume_settings.set_history_weight(out, historyWeight);
        cx_volume_settings.set_far_distance(out, farDistance);
        cx_volume_settings.set_depth_tolerance(out, depthTolerance);
        cx_volume_settings.set_composite_dither(out, compositeDither);
    }

    /** Reads the struct from {@code in}. */
    public static VolumeSettings readFrom(MemorySegment in) {
        VolumeSettings s = new VolumeSettings();
        s.cascadeCount = cx_volume_settings.get_cascade_count(in);
        for (int c = 0; c < MAX_CASCADES; c++) {
            s.lightTexels[c] = cx_volume_settings.get_light_texels(in, c);
            s.lightLayers[c] = cx_volume_settings.get_light_layers(in, c);
            s.lightTexel[c] = cx_volume_settings.get_light_texel(in, c);
        }
        s.lightReach = cx_volume_settings.get_light_reach(in);
        s.skyReach = cx_volume_settings.get_sky_reach(in);
        s.minLightSlope = cx_volume_settings.get_min_light_slope(in);
        s.bakeBudget = cx_volume_settings.get_bake_budget(in);
        s.maxBakeSteps = cx_volume_settings.get_max_bake_steps(in);
        s.divisor = cx_volume_settings.get_divisor(in);
        s.interleave = cx_volume_settings.get_interleave(in);
        s.maxSteps = cx_volume_settings.get_max_steps(in);
        s.minStep = cx_volume_settings.get_min_step(in);
        s.maxStep = cx_volume_settings.get_max_step(in);
        s.stepGrowth = cx_volume_settings.get_step_growth(in);
        s.emptyStride = cx_volume_settings.get_empty_stride(in);
        s.maxStepDepth = cx_volume_settings.get_max_step_depth(in);
        s.minTransmittance = cx_volume_settings.get_min_transmittance(in);
        s.lowStride = cx_volume_settings.get_low_stride(in);
        s.localLightStep = cx_volume_settings.get_local_light_step(in);
        s.cheapLightBelow = cx_volume_settings.get_cheap_light_below(in);
        s.localSkyStep = cx_volume_settings.get_local_sky_step(in);
        s.localQuality = cx_volume_settings.get_local_quality(in);
        s.lodFootprint = cx_volume_settings.get_lod_footprint(in);
        s.lodDither = cx_volume_settings.get_lod_dither(in);
        s.historyWeight = cx_volume_settings.get_history_weight(in);
        s.farDistance = cx_volume_settings.get_far_distance(in);
        s.depthTolerance = cx_volume_settings.get_depth_tolerance(in);
        s.compositeDither = cx_volume_settings.get_composite_dither(in);
        return s;
    }
}
