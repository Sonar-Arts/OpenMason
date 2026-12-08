package com.openmason.engine.rendering.water;

import org.joml.Matrix4f;
import org.joml.Vector3f;

import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;

/**
 * One frame's view of the water: the Java mirror of {@code cx_water_frame} ({@code cenda/render.h}, where every
 * field is documented). A host keeps one and refills it each frame. Marshalling only.
 */
public final class WaterFrame {

    /** {@code sizeof(cx_water_frame)}. */
    public static final long BYTES = 272;

    /** {@code CX_WATER_WAVES}: animate the surface. */
    public static final int WAVES = 1;
    /** {@code CX_WATER_UNDERWATER}: the eye is inside the water. */
    public static final int UNDERWATER = 2;
    /** {@code CX_WATER_FOG_SPHERICAL}: the default fog measures a sphere around the eye. */
    public static final int FOG_SPHERICAL = 4;

    /** The render origin, blocks. */
    public long originX, originY, originZ;
    public final Matrix4f projection = new Matrix4f();
    /** Render space to eye space. */
    public final Matrix4f view = new Matrix4f();
    /** The eye, render space. */
    public final Vector3f camera = new Vector3f();
    public float time;
    /** Toward the key light, unit. */
    public final Vector3f sunDirection = new Vector3f(0f, 1f, 0f);
    public final Vector3f sunColor = new Vector3f(1f);
    public float ambient = 1f;
    public final Vector3f skyHorizon = new Vector3f();
    public final Vector3f skyZenith = new Vector3f();
    public final Vector3f fogColor = new Vector3f();
    public float fogStart;
    public float fogEnd;
    public final Vector3f underwaterColor = new Vector3f();
    public float waveFadeEnd;
    public int flags = WAVES;
    /** Texture units the pass binds its scene copies on. */
    public int sceneDepthUnit;
    public int sceneColorUnit;

    private static final ValueLayout.OfLong I64 = ValueLayout.JAVA_LONG;
    private static final ValueLayout.OfInt I32 = ValueLayout.JAVA_INT;
    private static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;

    private final float[] matrix = new float[16];

    /** Writes the struct into {@code out} (at least {@link #BYTES}, 8-byte aligned). */
    public void writeTo(MemorySegment out) {
        out.set(I64, 0, originX);
        out.set(I64, 8, originY);
        out.set(I64, 16, originZ);
        long at = 24;
        at = put(out, at, projection);
        at = put(out, at, view);
        at = put(out, at, camera);
        out.set(F32, at, time);
        at += 4;
        at = put(out, at, sunDirection);
        at = put(out, at, sunColor);
        out.set(F32, at, ambient);
        at += 4;
        at = put(out, at, skyHorizon);
        at = put(out, at, skyZenith);
        at = put(out, at, fogColor);
        out.set(F32, at, fogStart);
        out.set(F32, at + 4, fogEnd);
        at += 8;
        at = put(out, at, underwaterColor);
        out.set(F32, at, waveFadeEnd);
        out.set(I32, at + 4, flags);
        out.set(I32, at + 8, sceneDepthUnit);
        out.set(I32, at + 12, sceneColorUnit);
        out.set(I32, at + 16, 0);
        at += 20;
        if (at != BYTES) throw new IllegalStateException("cx_water_frame layout drifted: " + at);
    }

    private long put(MemorySegment out, long at, Matrix4f m) {
        m.get(matrix);
        for (int i = 0; i < 16; i++) out.set(F32, at + i * 4L, matrix[i]);
        return at + 64;
    }

    private static long put(MemorySegment out, long at, Vector3f v) {
        out.set(F32, at, v.x);
        out.set(F32, at + 4, v.y);
        out.set(F32, at + 8, v.z);
        return at + 12;
    }
}
