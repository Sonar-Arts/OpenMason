package com.openmason.engine.model;

import org.joml.Vector3f;

/**
 * Open Mason's one model-facing standard. Every model is authored (and imported, {@code
 * CO_IMPORT_AXIS_OPENMASON}) with its <b>front toward -Z</b>, its own <b>right toward +X</b> and <b>up
 * +Y</b> (the {@link com.openmason.engine.character.CharacterProfile} frame, the editor's camera presets).
 * There are no per-model yaw offsets: a body's yaw is the JOML {@code rotateY(toRadians(yaw))} that turns
 * that front onto the way the body faces, so a model at yaw {@code y} faces {@link #forward} =
 * {@code (-sin y, 0, -cos y)}.
 *
 * <p>{@link #yawToward} is the same formula as native steering ({@code cn_steer_yaw_for}, {@link
 * com.openmason.engine.nav.Steer#yawFor}): {@code degrees(atan2(dx, dz)) + 180}, not wrapped, so a body
 * turned by either agrees bit for bit. Pure math, no native library.
 */
public final class ModelFacing {

    private ModelFacing() {
    }

    /**
     * The yaw (degrees) that turns a model's front (-Z) onto the horizontal direction (dx, dz):
     * {@code degrees(atan2(dx, dz)) + 180}, in (0, 360] for a non-zero direction, not wrapped.
     */
    public static float yawToward(float dx, float dz) {
        return (float) Math.toDegrees(Math.atan2(dx, dz)) + 180.0f;
    }

    /**
     * The yaw (degrees) of a model whose front points along the horizontal forward vector (fx, fz);
     * the inverse of {@link #forward}. Same value as {@link #yawToward}.
     */
    public static float yawOfForward(float fx, float fz) {
        return yawToward(fx, fz);
    }

    /**
     * The world direction a model at {@code yawDegrees} faces: its -Z front turned by JOML
     * {@code rotateY}, {@code (-sin yaw, 0, -cos yaw)}. Writes and returns {@code dest}.
     */
    public static Vector3f forward(float yawDegrees, Vector3f dest) {
        double r = Math.toRadians(yawDegrees);
        return dest.set((float) -Math.sin(r), 0.0f, (float) -Math.cos(r));
    }
}
