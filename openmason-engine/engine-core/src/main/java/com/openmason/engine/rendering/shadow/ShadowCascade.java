package com.openmason.engine.rendering.shadow;

import org.joml.Matrix4f;
import org.joml.Vector3f;

/**
 * What one sun-shadow cascade covers this frame, in render space ({@link com.openmason.engine.rendering.RenderOrigin}):
 * {@code mlt_cascade}, filled by {@link com.openmason.engine.rendering.lighting.MasonLights.SunSchedule#fit}. Reused from
 * frame to frame.
 */
public final class ShadowCascade {

    /** Render space to the light's clip space: what the map is drawn with and receivers sample it with. */
    public final Matrix4f lightViewProjRender = new Matrix4f();

    /** Center of the bounding sphere of the cascade's slice of the view. */
    public final Vector3f centerRender = new Vector3f();

    /** Radius of that sphere, blocks. */
    public float radius;

    /** View distance where the cascade ends. */
    public float splitFar;

    /** Blocks one texel of the map covers (the receivers' normal offset follows it). */
    public float texelWorldSize;
}
