package com.openmason.engine.rendering.water;

/**
 * Host GLSL spliced into the water surface's fragment stage ({@code /shaders/water/water_surface.frag}), with its
 * {@code #include} lines already resolved. It replaces any of the engine's default hooks by defining the hook's
 * macro next to its function:
 * <ul>
 *   <li>{@code WATER_HOST_SKY}: {@code vec3 waterSky(vec3 dir)}, the sky a reflection ray that leaves the screen
 *       sees;</li>
 *   <li>{@code WATER_HOST_SUN_VISIBILITY}: {@code float waterSunVisibility(vec3 pos)}, how much of the key light
 *       reaches the surface (cloud shadows, shadow maps);</li>
 *   <li>{@code WATER_HOST_LOCAL_LIGHT}: {@code vec3 waterLocalLight(vec3 color, vec3 albedo, vec3 pos, vec3
 *       normal)}, the host's own lights on the shaded surface;</li>
 *   <li>{@code WATER_HOST_FOG}: {@code vec3 waterFog(vec3 color, vec3 pos)}, everything between the eye and the
 *       surface (the host's fogs, weather, clouds in front).</li>
 * </ul>
 * The underwater pass takes one the same way ({@link UnderwaterShaderSource}, hook
 * {@code UNDERWATER_HOST_SUN_VISIBILITY}).
 * Positions are render space and colours the scene's working space. The GLSL may declare its own uniforms and read
 * the stage's (declared above the splice point).
 */
public record WaterShaderExtension(String glsl) {

    /** No host code: every hook is the engine's default. */
    public static final WaterShaderExtension NONE = new WaterShaderExtension("");

    public WaterShaderExtension {
        if (glsl == null) throw new IllegalArgumentException("glsl is null (use NONE)");
        if (glsl.contains("#version")) {
            throw new IllegalArgumentException("host water GLSL is spliced into a shader: no #version line");
        }
    }
}
