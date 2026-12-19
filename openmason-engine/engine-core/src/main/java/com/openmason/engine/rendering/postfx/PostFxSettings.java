package com.openmason.engine.rendering.postfx;

import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;

/**
 * The post stack's values (#127): the Java mirror of {@code cx_post_settings} ({@code cenda/render.h}, where every
 * field and its range is documented). Data the host owns; the engine's defaults, every effect off, come from the
 * native side ({@link com.openmason.engine.rendering.CendaRender#postDefaults()}), and the native side clamps what
 * it is given. Marshalling only.
 */
public final class PostFxSettings {

    /** {@code sizeof(cx_post_settings)}: 34 four-byte slots. */
    public static final long BYTES = 34 * 4;

    /** {@code CX_TONEMAPPER_ACES}: Narkowicz's fitted ACES, the curve the final pass always had. */
    public static final int TONEMAPPER_ACES = 0;
    /** {@code CX_TONEMAPPER_AGX}: Sobotka's AgX. */
    public static final int TONEMAPPER_AGX = 1;
    /** {@code CX_AA_NONE}. */
    public static final int AA_NONE = 0;
    /** {@code CX_AA_FXAA}: FXAA 3.11 quality on the display image. */
    public static final int AA_FXAA = 1;
    /** {@code CX_AA_SMAA}: SMAA 1x on the display image. */
    public static final int AA_SMAA = 2;
    /**
     * {@code CX_AA_TAA}: temporal; the host jitters its projection
     * ({@link com.openmason.engine.rendering.postfx.PostProcessingPipeline#jitterProjection}).
     */
    public static final int AA_TAA = 3;

    // tone curve + grading
    public int tonemapper;
    public boolean grade;
    public final float[] lift = new float[3];
    public final float[] gamma = new float[3];
    public final float[] gain = new float[3];
    public float saturation;
    public float lutStrength;
    // bloom
    public boolean bloom;
    public int bloomQuality;
    public float bloomThreshold;
    public float bloomKnee;
    public float bloomIntensity;
    public float bloomRadius;
    public float bloomClamp;
    // ambient occlusion
    public boolean ao;
    public int aoQuality;
    public float aoRadius;
    public float aoStrength;
    public float aoPower;
    public float aoBias;
    public float aoFadeStart;
    public float aoFadeEnd;
    public float aoTagTolerance;
    // anti-aliasing
    public int aa;
    public int aaQuality;
    public float fxaaSubpixel;
    public float taaFeedback;
    public float taaNear;

    private static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    private static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;

    /** A copy of this. */
    public PostFxSettings copy() {
        PostFxSettings c = new PostFxSettings();
        try (java.lang.foreign.Arena arena = java.lang.foreign.Arena.ofConfined()) {
            MemorySegment s = arena.allocate(BYTES, 4);
            writeTo(s);
            c.readFields(s);
        }
        return c;
    }

    /** Writes the struct into {@code out} (at least {@link #BYTES}). */
    public void writeTo(MemorySegment out) {
        out.set(I32, 0, tonemapper);
        out.set(I32, 4, grade ? 1 : 0);
        for (int i = 0; i < 3; i++) {
            out.set(F32, 8 + i * 4L, lift[i]);
            out.set(F32, 20 + i * 4L, gamma[i]);
            out.set(F32, 32 + i * 4L, gain[i]);
        }
        out.set(F32, 44, saturation);
        out.set(F32, 48, lutStrength);
        out.set(I32, 52, bloom ? 1 : 0);
        out.set(I32, 56, bloomQuality);
        out.set(F32, 60, bloomThreshold);
        out.set(F32, 64, bloomKnee);
        out.set(F32, 68, bloomIntensity);
        out.set(F32, 72, bloomRadius);
        out.set(F32, 76, bloomClamp);
        out.set(I32, 80, ao ? 1 : 0);
        out.set(I32, 84, aoQuality);
        out.set(F32, 88, aoRadius);
        out.set(F32, 92, aoStrength);
        out.set(F32, 96, aoPower);
        out.set(F32, 100, aoBias);
        out.set(F32, 104, aoFadeStart);
        out.set(F32, 108, aoFadeEnd);
        out.set(F32, 112, aoTagTolerance);
        out.set(I32, 116, aa);
        out.set(I32, 120, aaQuality);
        out.set(F32, 124, fxaaSubpixel);
        out.set(F32, 128, taaFeedback);
        out.set(F32, 132, taaNear);
    }

    /** Reads the struct from {@code in}. */
    public static PostFxSettings readFrom(MemorySegment in) {
        PostFxSettings s = new PostFxSettings();
        s.readFields(in);
        return s;
    }

    private void readFields(MemorySegment in) {
        tonemapper = in.get(I32, 0);
        grade = in.get(I32, 4) != 0;
        for (int i = 0; i < 3; i++) {
            lift[i] = in.get(F32, 8 + i * 4L);
            gamma[i] = in.get(F32, 20 + i * 4L);
            gain[i] = in.get(F32, 32 + i * 4L);
        }
        saturation = in.get(F32, 44);
        lutStrength = in.get(F32, 48);
        bloom = in.get(I32, 52) != 0;
        bloomQuality = in.get(I32, 56);
        bloomThreshold = in.get(F32, 60);
        bloomKnee = in.get(F32, 64);
        bloomIntensity = in.get(F32, 68);
        bloomRadius = in.get(F32, 72);
        bloomClamp = in.get(F32, 76);
        ao = in.get(I32, 80) != 0;
        aoQuality = in.get(I32, 84);
        aoRadius = in.get(F32, 88);
        aoStrength = in.get(F32, 92);
        aoPower = in.get(F32, 96);
        aoBias = in.get(F32, 100);
        aoFadeStart = in.get(F32, 104);
        aoFadeEnd = in.get(F32, 108);
        aoTagTolerance = in.get(F32, 112);
        aa = in.get(I32, 116);
        aaQuality = in.get(I32, 120);
        fxaaSubpixel = in.get(F32, 124);
        taaFeedback = in.get(F32, 128);
        taaNear = in.get(F32, 132);
    }
}
