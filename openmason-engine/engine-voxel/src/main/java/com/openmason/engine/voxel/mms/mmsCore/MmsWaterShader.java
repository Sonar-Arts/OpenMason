package com.openmason.engine.voxel.mms.mmsCore;

import com.openmason.engine.rendering.shaders.ShaderResourceLoader;

/**
 * The vertex stage of the engine's voxel water meshes ({@code /shaders/voxel/water_quads.vert}): pulled
 * WATERQUAD16 records ({@link MmsWaterQuadCodec}), octree LOD node water tops ({@link MmsLodQuadCodec} node mode)
 * and per-vertex water meshes, displaced by the water pass's waves. Link it with
 * {@link com.openmason.engine.rendering.water.WaterShaderSource#fragment} and draw inside
 * {@link com.openmason.engine.rendering.CendaRender.Water}. Its {@code u_quads} sampler reads
 * {@link MmsQuadCodec#QUAD_TEXTURE_UNIT}.
 */
public final class MmsWaterShader {

    /** The vertex stage's resource path. */
    public static final String VERTEX = "/shaders/voxel/water_quads.vert";
    /** The quad-buffer sampler the host points at {@link MmsQuadCodec#QUAD_TEXTURE_UNIT}. */
    public static final String QUADS_UNIFORM = "u_quads";

    private MmsWaterShader() {
    }

    /** The vertex stage as GLSL text. */
    public static String vertexSource() {
        // A lambda, so the caller-sensitive lookup happens in this module.
        return ShaderResourceLoader.load(VERTEX, path -> MmsWaterShader.class.getResourceAsStream(path));
    }
}
