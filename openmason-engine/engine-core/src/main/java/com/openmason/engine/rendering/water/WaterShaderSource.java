package com.openmason.engine.rendering.water;

import com.openmason.engine.rendering.shaders.ShaderResourceLoader;

/**
 * The water surface's fragment stage as GLSL text: the engine's {@code /shaders/water/water_surface.frag} with a
 * host's hooks spliced in. GL-free. The matching vertex stage belongs to whatever draws the water meshes (voxel
 * water: engine-voxel's {@code WaterMeshShader}); it writes {@code vWorldPos}, {@code vViewPos}, {@code vNormal},
 * {@code vFalling}, {@code vWaterDepth} (flat) and {@code vFlow} (flat). The linked program is what
 * {@link com.openmason.engine.rendering.CendaRender.Water#begin} takes.
 */
public final class WaterShaderSource {

    /** The fragment stage's resource path. */
    public static final String FRAGMENT = "/shaders/water/water_surface.frag";
    /** The line of the fragment stage a host's GLSL replaces. */
    public static final String HOOK_MARKER = "// @water-host-hooks";

    private WaterShaderSource() {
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
