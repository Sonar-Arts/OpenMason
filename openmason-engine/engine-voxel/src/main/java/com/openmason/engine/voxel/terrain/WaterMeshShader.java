package com.openmason.engine.voxel.terrain;

import com.openmason.engine.rendering.shaders.ShaderResourceLoader;

/**
 * The vertex stage of a voxel world's water ({@code /shaders/voxel/water_quads.vert}): the near world's water quads and
 * the far nodes' sheets, displaced by the water pass's waves. Link it with
 * {@link com.openmason.engine.rendering.water.WaterShaderSource#fragment} and draw inside
 * {@link com.openmason.engine.rendering.CendaRender.Water}. {@link MasonTerrain#QUADS_UNIFORM} reads
 * {@link MasonTerrain#QUAD_TEXTURE_UNIT}.
 */
public final class WaterMeshShader {

    /** The vertex stage's resource path. */
    public static final String VERTEX = "/shaders/voxel/water_quads.vert";

    private WaterMeshShader() {
    }

    /** The vertex stage as GLSL text. */
    public static String vertexSource() {
        // A lambda, so the caller-sensitive lookup happens in this module.
        return ShaderResourceLoader.load(VERTEX, path -> WaterMeshShader.class.getResourceAsStream(path));
    }
}
