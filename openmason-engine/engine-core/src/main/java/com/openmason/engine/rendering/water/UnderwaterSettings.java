package com.openmason.engine.rendering.water;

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
            out.set(F32, i * 4L, extinction[i]);
            out.set(F32, 12 + i * 4L, scatterColor[i]);
        }
        out.set(F32, 24, depthFalloff);
        out.set(F32, 28, minLight);
        out.set(F32, 32, causticsStrength);
        out.set(F32, 36, causticsScale);
        out.set(F32, 40, causticsDepth);
        out.set(F32, 44, shaftStrength);
        out.set(I32, 48, shaftSteps);
        out.set(F32, 52, shaftDistance);
        out.set(F32, 56, shaftScale);
        out.set(F32, 60, distortion);
        out.set(F32, 64, patternPeriod);
    }

    /** Reads the struct from {@code in}. */
    public static UnderwaterSettings readFrom(MemorySegment in) {
        UnderwaterSettings s = new UnderwaterSettings();
        for (int i = 0; i < 3; i++) {
            s.extinction[i] = in.get(F32, i * 4L);
            s.scatterColor[i] = in.get(F32, 12 + i * 4L);
        }
        s.depthFalloff = in.get(F32, 24);
        s.minLight = in.get(F32, 28);
        s.causticsStrength = in.get(F32, 32);
        s.causticsScale = in.get(F32, 36);
        s.causticsDepth = in.get(F32, 40);
        s.shaftStrength = in.get(F32, 44);
        s.shaftSteps = in.get(I32, 48);
        s.shaftDistance = in.get(F32, 52);
        s.shaftScale = in.get(F32, 56);
        s.distortion = in.get(F32, 60);
        s.patternPeriod = in.get(F32, 64);
        return s;
    }
}
