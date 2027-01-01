package com.openmason.engine.rendering.volume;

import org.joml.Matrix4f;
import org.joml.Vector3f;

import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;

/**
 * One frame of the volumetrics pass: the Java mirror of {@code cx_volume_frame} ({@code cenda/render.h}). A host
 * keeps one and refills it each frame. Marshalling only.
 */
public final class VolumeFrame {

    /** {@code sizeof(cx_volume_frame)}. */
    public static final long BYTES = 264;
    /** {@code CX_VOLUME_MAX_LIGHTS}. */
    public static final int MAX_LIGHTS = 2;

    /** {@code CX_VOLUME_LIGHT}: bake this frame's share of the light volume. */
    public static final int LIGHT = 1;
    /** {@code CX_VOLUME_DRAW}: march, accumulate and composite into the bound draw framebuffer. */
    public static final int DRAW = 2;
    /** {@code CX_VOLUME_RESET_HISTORY}: a camera cut. */
    public static final int RESET_HISTORY = 4;
    /** {@code CX_VOLUME_REBUILD_LIGHT}: bake every layer of the light volume now. */
    public static final int REBUILD_LIGHT = 8;

    /** The render origin, blocks. */
    public long originX, originY, originZ;
    public final Matrix4f projection = new Matrix4f();
    /** Render space to eye space. */
    public final Matrix4f view = new Matrix4f();
    /** The eye, render space. */
    public final Vector3f camera = new Vector3f();
    /** The medium's slab, render-space heights. */
    public float slabBottom, slabTop = 1f;
    /**
     * How fast the slab sinks away from the eye: the medium is drawn {@code curve * d * d} blocks lower where it is
     * {@code d} blocks off over the ground, so a layer comes down to the horizon. 0 = level.
     */
    public float curve;
    /** The medium thins out from {@code fadeStart} blocks over the ground and is gone at {@code fadeEnd}. */
    public float fadeStart, fadeEnd = 1f;
    /**
     * The scene's own surfaces dissolve into the sky behind them from {@code dissolveStart} blocks over the ground and
     * are gone at {@code dissolveEnd}: the medium behind them shows through as the sky does. {@code dissolveEnd <=
     * dissolveStart}: they never do.
     */
    public float dissolveStart, dissolveEnd;
    /** Ray distances where medium and low quality begin. */
    public float lodMedium = 1e9f, lodLow = 1e9f;
    public int lightCount = 1;
    /** Toward each light, unit. */
    public final Vector3f[] lightDirection = {new Vector3f(0f, 1f, 0f), new Vector3f(0f, 1f, 0f)};
    /** Which march program, 0 .. variants - 1. */
    public int variant;
    public int flags = LIGHT | DRAW;
    /** Five different texture units for the pass's 2D textures. */
    public final int[] units2d = new int[5];
    /** Two more for the light volume's cascades. */
    public final int[] units3d = new int[2];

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
        out.set(F32, at, slabBottom);
        out.set(F32, at + 4, slabTop);
        out.set(F32, at + 8, fadeStart);
        out.set(F32, at + 12, fadeEnd);
        out.set(F32, at + 16, lodMedium);
        out.set(F32, at + 20, lodLow);
        out.set(I32, at + 24, lightCount);
        at += 28;
        for (int i = 0; i < MAX_LIGHTS; i++) at = put(out, at, lightDirection[i]);
        out.set(I32, at, variant);
        out.set(I32, at + 4, flags);
        at += 8;
        for (int i = 0; i < 5; i++) out.set(I32, at + i * 4L, units2d[i]);
        at += 20;
        for (int i = 0; i < 2; i++) out.set(I32, at + i * 4L, units3d[i]);
        out.set(F32, at + 8, curve);
        out.set(F32, at + 12, dissolveStart);
        out.set(F32, at + 16, dissolveEnd);
        at += 20;
        if (at != BYTES) throw new IllegalStateException("cx_volume_frame layout drifted: " + at);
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
