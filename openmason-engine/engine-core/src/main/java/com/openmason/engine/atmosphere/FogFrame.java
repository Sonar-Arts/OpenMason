package com.openmason.engine.atmosphere;

import com.openmason.engine.abi.AtmosphereAbi.matm_fog_frame;

import org.joml.Vector3f;

import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;

/**
 * One frame's air, as the host's sky and weather resolved it: the Java mirror of {@code matm_fog_frame}
 * ({@code mason/atmosphere.h}, where every field is documented). Reused across frames. Marshalling only.
 */
public final class FogFrame {

    /** {@code sizeof(matm_fog_frame)}. */
    public static final long BYTES = matm_fog_frame.BYTES;

    /** {@code MATM_FOG_SPHERICAL}: the far dissolve measures a sphere round the eye, not a cylinder. */
    public static final int SPHERICAL = 1;
    /** {@code MATM_FOG_SCENE_MIX}: mix in the scene's working space, not as the screen shows it. */
    public static final int SCENE_MIX = 2;

    public final float[] eye = new float[3];
    public float eyeHeight;
    public float distanceStart;
    public float distanceEnd;
    public float exposure = 1f;
    public int flags;
    public final float[] color = new float[3];
    public float hazeScale = 1f;
    public final float[] sunDirection = {0f, 1f, 0f};
    public float sunsetCoverage;
    public final float[] sunsetGold = new float[3];
    public float twilightBand;
    public final float[] earthShadow = new float[3];
    public float earthShadowHeight;
    public final float[] aureole = new float[3];
    public float aureoleWidth = 0.25f;
    public final float[] mediumColor = new float[3];
    public float mediumDensity;
    public float mediumDepth;
    /** The final pass's tone curve ({@code tone_mapper}): {@link #TONE_MAPPER_ACES} or {@link #TONE_MAPPER_AGX}. */
    public int toneMapper;
    /** The eye's world place, where the ground fog's map is read. */
    public double eyeX;
    public double eyeZ;
    /** The light the ground fog scatters toward the eye, scene space, and its density's scale (0 = none). */
    public final float[] groundColor = new float[3];
    public float groundStrength;

    /** {@code CX_TONEMAPPER_ACES}. */
    public static final int TONE_MAPPER_ACES = 0;
    /** {@code CX_TONEMAPPER_AGX}. */
    public static final int TONE_MAPPER_AGX = 1;

    private static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;

    /**
     * Takes from {@code sky} everything the fog shares with it: the horizon's colour, the evening's gold, the Earth's
     * shadow, the aureole and the exposure. Pass the {@linkplain SkyState#veiled veiled} sky, the one the frame draws.
     */
    public void sky(SkyState sky) {
        exposure = sky.exposure();
        set3(color, sky.clearSkyColor());
        set3(sunDirection, sky.sunDir());
        sunsetCoverage = sky.sunsetCoverage();
        set3(sunsetGold, sky.sunsetColor());
        twilightBand = sky.twilightBand();
        set3(earthShadow, sky.earthShadowColor());
        earthShadowHeight = sky.earthShadowHeight();
        set3(aureole, sky.aureole());
        aureoleWidth = sky.aureoleWidth();
    }

    private static void set3(float[] dest, Vector3f v) {
        dest[0] = v.x;
        dest[1] = v.y;
        dest[2] = v.z;
    }

    private static void put3(MemorySegment out, long at, float[] v) {
        out.set(F32, at, v[0]);
        out.set(F32, at + 4, v[1]);
        out.set(F32, at + 8, v[2]);
    }

    /** Writes the struct into {@code out} (at least {@link #BYTES}). */
    public void writeTo(MemorySegment out) {
        put3(out, matm_fog_frame.eye, eye);
        matm_fog_frame.set_eye_height(out, eyeHeight);
        matm_fog_frame.set_distance_start(out, distanceStart);
        matm_fog_frame.set_distance_end(out, distanceEnd);
        matm_fog_frame.set_exposure(out, exposure);
        matm_fog_frame.set_flags(out, flags);
        put3(out, matm_fog_frame.color, color);
        matm_fog_frame.set_haze_scale(out, hazeScale);
        put3(out, matm_fog_frame.sun_direction, sunDirection);
        matm_fog_frame.set_sunset_coverage(out, sunsetCoverage);
        put3(out, matm_fog_frame.sunset_gold, sunsetGold);
        matm_fog_frame.set_twilight_band(out, twilightBand);
        put3(out, matm_fog_frame.earth_shadow, earthShadow);
        matm_fog_frame.set_earth_shadow_height(out, earthShadowHeight);
        put3(out, matm_fog_frame.aureole, aureole);
        matm_fog_frame.set_aureole_width(out, aureoleWidth);
        put3(out, matm_fog_frame.medium_color, mediumColor);
        matm_fog_frame.set_medium_density(out, mediumDensity);
        matm_fog_frame.set_medium_depth(out, mediumDepth);
        matm_fog_frame.set_tone_mapper(out, toneMapper);
        matm_fog_frame.set_eye_x(out, eyeX);
        matm_fog_frame.set_eye_z(out, eyeZ);
        put3(out, matm_fog_frame.ground_color, groundColor);
        matm_fog_frame.set_ground_strength(out, groundStrength);
    }
}
