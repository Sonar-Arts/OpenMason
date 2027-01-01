package com.openmason.engine.rendering.water;

import com.openmason.engine.abi.RenderAbi.cx_underwater_settings;

import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;

/**
 * The water volume's look from inside: the Java mirror of {@code cx_underwater_settings} ({@code cenda/render.h},
 * where every field is documented). Data the host owns; the engine's defaults come from the native side
 * ({@link com.openmason.engine.rendering.CendaRender#underwaterDefaults()}). Marshalling only.
 */
public final class UnderwaterSettings {

    /** {@code sizeof(cx_underwater_settings)}. */
    public static final long BYTES = 17 * 4;

    public final float[] extinction = new float[3];
    public final float[] scatterColor = new float[3];
    public float depthFalloff;
    public float minLight;
    public float causticsStrength;
    public float causticsScale;
    public float causticsDepth;
    public float shaftStrength;
    public int shaftSteps;
    public float shaftDistance;
    public float shaftScale;
    public float distortion;
    public float patternPeriod;

    private static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    private static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;

    /** Writes the struct into {@code out} (at least {@link #BYTES}). */
    public void writeTo(MemorySegment out) {
        for (int i = 0; i < 3; i++) {
            cx_underwater_settings.set_extinction(out, i, extinction[i]);
            cx_underwater_settings.set_scatter_color(out, i, scatterColor[i]);
        }
        cx_underwater_settings.set_depth_falloff(out, depthFalloff);
        cx_underwater_settings.set_min_light(out, minLight);
        cx_underwater_settings.set_caustics_strength(out, causticsStrength);
        cx_underwater_settings.set_caustics_scale(out, causticsScale);
        cx_underwater_settings.set_caustics_depth(out, causticsDepth);
        cx_underwater_settings.set_shaft_strength(out, shaftStrength);
        cx_underwater_settings.set_shaft_steps(out, shaftSteps);
        cx_underwater_settings.set_shaft_distance(out, shaftDistance);
        cx_underwater_settings.set_shaft_scale(out, shaftScale);
        cx_underwater_settings.set_distortion(out, distortion);
        cx_underwater_settings.set_pattern_period(out, patternPeriod);
    }

    /** Reads the struct from {@code in}. */
    public static UnderwaterSettings readFrom(MemorySegment in) {
        UnderwaterSettings s = new UnderwaterSettings();
        for (int i = 0; i < 3; i++) {
            s.extinction[i] = cx_underwater_settings.get_extinction(in, i);
            s.scatterColor[i] = cx_underwater_settings.get_scatter_color(in, i);
        }
        s.depthFalloff = cx_underwater_settings.get_depth_falloff(in);
        s.minLight = cx_underwater_settings.get_min_light(in);
        s.causticsStrength = cx_underwater_settings.get_caustics_strength(in);
        s.causticsScale = cx_underwater_settings.get_caustics_scale(in);
        s.causticsDepth = cx_underwater_settings.get_caustics_depth(in);
        s.shaftStrength = cx_underwater_settings.get_shaft_strength(in);
        s.shaftSteps = cx_underwater_settings.get_shaft_steps(in);
        s.shaftDistance = cx_underwater_settings.get_shaft_distance(in);
        s.shaftScale = cx_underwater_settings.get_shaft_scale(in);
        s.distortion = cx_underwater_settings.get_distortion(in);
        s.patternPeriod = cx_underwater_settings.get_pattern_period(in);
        return s;
    }
}
