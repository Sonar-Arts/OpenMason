package com.openmason.engine.rendering.postfx;

import com.openmason.engine.abi.RenderAbi;
import com.openmason.engine.abi.RenderAbi.cx_post_settings;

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
    public static final int TONEMAPPER_ACES = RenderAbi.CX_TONEMAPPER_ACES;
    /** {@code CX_TONEMAPPER_AGX}: Sobotka's AgX. */
    public static final int TONEMAPPER_AGX = RenderAbi.CX_TONEMAPPER_AGX;
    /** {@code CX_AA_NONE}. */
    public static final int AA_NONE = RenderAbi.CX_AA_NONE;
    /** {@code CX_AA_FXAA}: FXAA 3.11 quality on the display image. */
    public static final int AA_FXAA = RenderAbi.CX_AA_FXAA;
    /** {@code CX_AA_SMAA}: SMAA 1x on the display image. */
    public static final int AA_SMAA = RenderAbi.CX_AA_SMAA;
    /**
     * {@code CX_AA_TAA}: temporal; the host jitters its projection
     * ({@link com.openmason.engine.rendering.postfx.PostProcessingPipeline#jitterProjection}).
     */
    public static final int AA_TAA = RenderAbi.CX_AA_TAA;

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
        cx_post_settings.set_tonemapper(out, tonemapper);
        cx_post_settings.set_grade(out, grade ? 1 : 0);
        for (int i = 0; i < 3; i++) {
            cx_post_settings.set_lift(out, i, lift[i]);
            cx_post_settings.set_gamma(out, i, gamma[i]);
            cx_post_settings.set_gain(out, i, gain[i]);
        }
        cx_post_settings.set_saturation(out, saturation);
        cx_post_settings.set_lut_strength(out, lutStrength);
        cx_post_settings.set_bloom(out, bloom ? 1 : 0);
        cx_post_settings.set_bloom_quality(out, bloomQuality);
        cx_post_settings.set_bloom_threshold(out, bloomThreshold);
        cx_post_settings.set_bloom_knee(out, bloomKnee);
        cx_post_settings.set_bloom_intensity(out, bloomIntensity);
        cx_post_settings.set_bloom_radius(out, bloomRadius);
        cx_post_settings.set_bloom_clamp(out, bloomClamp);
        cx_post_settings.set_ao(out, ao ? 1 : 0);
        cx_post_settings.set_ao_quality(out, aoQuality);
        cx_post_settings.set_ao_radius(out, aoRadius);
        cx_post_settings.set_ao_strength(out, aoStrength);
        cx_post_settings.set_ao_power(out, aoPower);
        cx_post_settings.set_ao_bias(out, aoBias);
        cx_post_settings.set_ao_fade_start(out, aoFadeStart);
        cx_post_settings.set_ao_fade_end(out, aoFadeEnd);
        cx_post_settings.set_ao_tag_tolerance(out, aoTagTolerance);
        cx_post_settings.set_aa(out, aa);
        cx_post_settings.set_aa_quality(out, aaQuality);
        cx_post_settings.set_fxaa_subpixel(out, fxaaSubpixel);
        cx_post_settings.set_taa_feedback(out, taaFeedback);
        cx_post_settings.set_taa_near(out, taaNear);
    }

    /** Reads the struct from {@code in}. */
    public static PostFxSettings readFrom(MemorySegment in) {
        PostFxSettings s = new PostFxSettings();
        s.readFields(in);
        return s;
    }

    private void readFields(MemorySegment in) {
        tonemapper = cx_post_settings.get_tonemapper(in);
        grade = cx_post_settings.get_grade(in) != 0;
        for (int i = 0; i < 3; i++) {
            lift[i] = cx_post_settings.get_lift(in, i);
            gamma[i] = cx_post_settings.get_gamma(in, i);
            gain[i] = cx_post_settings.get_gain(in, i);
        }
        saturation = cx_post_settings.get_saturation(in);
        lutStrength = cx_post_settings.get_lut_strength(in);
        bloom = cx_post_settings.get_bloom(in) != 0;
        bloomQuality = cx_post_settings.get_bloom_quality(in);
        bloomThreshold = cx_post_settings.get_bloom_threshold(in);
        bloomKnee = cx_post_settings.get_bloom_knee(in);
        bloomIntensity = cx_post_settings.get_bloom_intensity(in);
        bloomRadius = cx_post_settings.get_bloom_radius(in);
        bloomClamp = cx_post_settings.get_bloom_clamp(in);
        ao = cx_post_settings.get_ao(in) != 0;
        aoQuality = cx_post_settings.get_ao_quality(in);
        aoRadius = cx_post_settings.get_ao_radius(in);
        aoStrength = cx_post_settings.get_ao_strength(in);
        aoPower = cx_post_settings.get_ao_power(in);
        aoBias = cx_post_settings.get_ao_bias(in);
        aoFadeStart = cx_post_settings.get_ao_fade_start(in);
        aoFadeEnd = cx_post_settings.get_ao_fade_end(in);
        aoTagTolerance = cx_post_settings.get_ao_tag_tolerance(in);
        aa = cx_post_settings.get_aa(in);
        aaQuality = cx_post_settings.get_aa_quality(in);
        fxaaSubpixel = cx_post_settings.get_fxaa_subpixel(in);
        taaFeedback = cx_post_settings.get_taa_feedback(in);
        taaNear = cx_post_settings.get_taa_near(in);
    }
}
