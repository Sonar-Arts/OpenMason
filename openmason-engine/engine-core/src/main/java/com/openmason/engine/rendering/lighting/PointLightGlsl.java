package com.openmason.engine.rendering.lighting;

import com.openmason.engine.rendering.shaders.ShaderResourceLoader;

/**
 * The engine's point-light GLSL ({@code /shaders/lighting/}, OpenMason #131) with its includes resolved, for
 * renderers that assemble shader source inline. File-backed shaders include the files directly:
 * {@code #include "/shaders/lighting/point_lights.glsl"} (and {@code far_lights.glsl} after it). Every program
 * that uses them must be attached to the light block once ({@link MasonLights.Block#attach(int)}).
 */
public final class PointLightGlsl {

    public static final String PATH = "/shaders/lighting/point_lights.glsl";
    public static final String FAR_PATH = "/shaders/lighting/far_lights.glsl";

    /** {@code MAX_POINT_LIGHTS}: the near lights the block holds. */
    public static final int MAX_LIGHTS = MasonLights.MAX_NEAR;

    /** point_lights.glsl: the block, point shadows, bounce light and {@code pointLightContribution}. */
    public static final String SOURCE = ShaderResourceLoader.load(PATH);
    /** far_lights.glsl: {@code farLightContribution} (needs {@link #SOURCE} before it). */
    public static final String FAR_SOURCE = ShaderResourceLoader.load(FAR_PATH);

    private PointLightGlsl() {}
}
