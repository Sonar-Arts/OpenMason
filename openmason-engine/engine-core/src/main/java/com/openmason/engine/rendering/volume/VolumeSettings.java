package com.openmason.engine.rendering.volume;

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
    public static final int MAX_CASCADES = 2;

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
        out.set(I32, 0, cascadeCount);
        for (int c = 0; c < MAX_CASCADES; c++) {
            out.set(I32, 4 + c * 4L, lightTexels[c]);
            out.set(I32, 12 + c * 4L, lightLayers[c]);
            out.set(F32, 20 + c * 4L, lightTexel[c]);
        }
        out.set(F32, 28, lightReach);
        out.set(F32, 32, skyReach);
        out.set(F32, 36, minLightSlope);
        out.set(I32, 40, bakeBudget);
        out.set(I32, 44, maxBakeSteps);
        out.set(I32, 48, divisor);
        out.set(I32, 52, interleave);
        out.set(I32, 56, maxSteps);
        out.set(F32, 60, minStep);
        out.set(F32, 64, maxStep);
        out.set(F32, 68, stepGrowth);
        out.set(F32, 72, emptyStride);
        out.set(F32, 76, maxStepDepth);
        out.set(F32, 80, minTransmittance);
        out.set(F32, 84, lowStride);
        out.set(F32, 88, localLightStep);
        out.set(F32, 92, cheapLightBelow);
        out.set(F32, 96, localSkyStep);
        out.set(I32, 100, localQuality);
        out.set(F32, 104, lodFootprint);
        out.set(F32, 108, lodDither);
        out.set(F32, 112, historyWeight);
        out.set(F32, 116, farDistance);
        out.set(F32, 120, depthTolerance);
        out.set(F32, 124, compositeDither);
    }

    /** Reads the struct from {@code in}. */
    public static VolumeSettings readFrom(MemorySegment in) {
        VolumeSettings s = new VolumeSettings();
        s.cascadeCount = in.get(I32, 0);
        for (int c = 0; c < MAX_CASCADES; c++) {
            s.lightTexels[c] = in.get(I32, 4 + c * 4L);
            s.lightLayers[c] = in.get(I32, 12 + c * 4L);
            s.lightTexel[c] = in.get(F32, 20 + c * 4L);
        }
        s.lightReach = in.get(F32, 28);
        s.skyReach = in.get(F32, 32);
        s.minLightSlope = in.get(F32, 36);
        s.bakeBudget = in.get(I32, 40);
        s.maxBakeSteps = in.get(I32, 44);
        s.divisor = in.get(I32, 48);
        s.interleave = in.get(I32, 52);
        s.maxSteps = in.get(I32, 56);
        s.minStep = in.get(F32, 60);
        s.maxStep = in.get(F32, 64);
        s.stepGrowth = in.get(F32, 68);
        s.emptyStride = in.get(F32, 72);
        s.maxStepDepth = in.get(F32, 76);
        s.minTransmittance = in.get(F32, 80);
        s.lowStride = in.get(F32, 84);
        s.localLightStep = in.get(F32, 88);
        s.cheapLightBelow = in.get(F32, 92);
        s.localSkyStep = in.get(F32, 96);
        s.localQuality = in.get(I32, 100);
        s.lodFootprint = in.get(F32, 104);
        s.lodDither = in.get(F32, 108);
        s.historyWeight = in.get(F32, 112);
        s.farDistance = in.get(F32, 116);
        s.depthTolerance = in.get(F32, 120);
        s.compositeDither = in.get(F32, 124);
        return s;
    }
}
