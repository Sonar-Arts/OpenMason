package com.openmason.engine.rendering.water;

import com.openmason.engine.rendering.shaders.ShaderResourceLoader;

/**
 * The underwater pass's stages as GLSL text, for a host that links its own program to hook into the pass
 * ({@link com.openmason.engine.rendering.CendaRender.Underwater#draw(int, UnderwaterFrame)}): the engine's
 * fullscreen vertex stage and {@code /shaders/water/underwater.frag} with the host's GLSL spliced in. GL-free.
 *
 * <p>The one hook, replaced by defining its macro next to the function: {@code UNDERWATER_HOST_SUN_VISIBILITY},
 * {@code float underwaterSunVisibility(vec3 pos)} - how much of the key light reaches the render-space point
 * {@code pos} in the water (the host's shadow maps, cloud shadows). Sun shafts and caustics appear only where it
 * does. The GLSL may declare its own uniforms and read the stage's (declared above the splice point).
 */
public final class UnderwaterShaderSource {

    /** The vertex stage's resource path: a fullscreen triangle writing {@code vUv}. */
    public static final String VERTEX = "/shaders/postfx/fullscreen.vert";
    /** The fragment stage's resource path. */
    public static final String FRAGMENT = "/shaders/water/underwater.frag";
    /** The line of the fragment stage a host's GLSL replaces. */
    public static final String HOOK_MARKER = "// @underwater-host-hooks";

    private UnderwaterShaderSource() {
    }

    /** The vertex stage. */
    public static String vertex() {
        return ShaderResourceLoader.load(VERTEX);
    }

    /** The fragment stage with the engine's default hooks. */
    public static String fragment() {
        return fragment(WaterShaderExtension.NONE);
    }

    /** The fragment stage with {@code extension}'s GLSL in place of the marker line. */
    public static String fragment(WaterShaderExtension extension) {
        String source = ShaderResourceLoader.load(FRAGMENT);
        int at = source.indexOf(HOOK_MARKER);
        if (at < 0) throw new IllegalStateException(FRAGMENT + " has no line '" + HOOK_MARKER + "'");
        return source.substring(0, at) + extension.glsl() + source.substring(at + HOOK_MARKER.length());
    }
}
