package com.openmason.engine.rendering.water;

import com.openmason.engine.abi.RenderAbi.cx_underwater_frame;

import org.joml.Matrix4f;
import org.joml.Vector3f;

import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;

/**
 * One frame's view for the underwater pass: the Java mirror of {@code cx_underwater_frame} ({@code
 * cenda/render.h}). A host keeps one and refills it each frame. Marshalling only.
 */
public final class UnderwaterFrame {

    /** {@code sizeof(cx_underwater_frame)}. */
    public static final long BYTES = cx_underwater_frame.BYTES;

    /** The render origin, blocks. */
    public long originX, originY, originZ;
    public final Matrix4f projection = new Matrix4f();
    /** Render space to eye space. */
    public final Matrix4f view = new Matrix4f();
    /** The eye, render space. */
    public final Vector3f camera = new Vector3f();
    /** The water surface above the eye, render space. */
    public float surfaceY;
    public float time;
    /** Toward the key light, unit. */
    public final Vector3f sunDirection = new Vector3f(0f, 1f, 0f);
    public final Vector3f sunColor = new Vector3f(1f);
    public float ambient = 1f;
    /** Texture units the pass binds its scene copies on. */
    public int sceneDepthUnit;
    public int sceneColorUnit;

    private static final ValueLayout.OfFloat F32 = ValueLayout.JAVA_FLOAT;

    private final float[] matrix = new float[16];

    /** Writes the struct into {@code out} (at least {@link #BYTES}, 8-byte aligned). */
    public void writeTo(MemorySegment out) {
        cx_underwater_frame.set_origin(out, 0, originX);
        cx_underwater_frame.set_origin(out, 1, originY);
        cx_underwater_frame.set_origin(out, 2, originZ);
        long at = put(out, cx_underwater_frame.projection, projection);
        at = put(out, cx_underwater_frame.view, view);
        at = put(out, cx_underwater_frame.camera, camera);
        cx_underwater_frame.set_surface_y(out, surfaceY);
        cx_underwater_frame.set_time(out, time);
        at += 8;
        at = put(out, cx_underwater_frame.sun_direction, sunDirection);
        at = put(out, cx_underwater_frame.sun_color, sunColor);
        cx_underwater_frame.set_ambient(out, ambient);
        cx_underwater_frame.set_scene_depth_unit(out, sceneDepthUnit);
        cx_underwater_frame.set_scene_color_unit(out, sceneColorUnit);
        at += 12;
        if (at != BYTES) throw new IllegalStateException("cx_underwater_frame layout drifted: " + at);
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
