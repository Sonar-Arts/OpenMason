package com.openmason.engine.rendering.model.draw;

import com.openmason.engine.rendering.shaders.ShaderResourceLoader;

/**
 * GLSL of model normals (OpenMason #169), shared by every lit model shader (the engine's {@link ModelRenderer} and
 * hosts' own entity shaders).
 *
 * <p>Per vertex, attribute {@link #NORMAL_LOCATION} holds an octahedral snorm16 pair (an INTEGER attribute,
 * {@code ivec2}; {@code model_shading.h}'s {@code octDecode}). The pair {@link #FLAT} {@code (-32768, -32768)}, which
 * the encoder never writes, marks a FLAT-shaded corner: such corners are lit with the exact face normal of the drawn
 * (posed, skinned) triangle from screen-space derivatives, as every model was before #169 - so flat faces stay exactly
 * flat even when skinning bends them (Blender recomputes normals after deforming, too). A mesh without a normal buffer
 * ({@code u_hasNormals} false) is flat everywhere.
 *
 * <p>Vertex stage: splice {@link #VERTEX} (after {@link ModelSkinGlsl#VERTEX}) and write the two varyings
 * {@code vNormal} / {@code vSmooth}:
 * <pre>
 *   mat4 skin = skinMatrix();
 *   vec4 worldPos = model * skinPosition(skin, aPos);
 *   vSmooth = modelNormalSmooth();
 *   vNormal = modelWorldNormal(model, skin);
 * </pre>
 * Fragment stage: splice {@link #FRAGMENT} and light with {@code modelShadingNormal(vNormal, vSmooth, worldPos)}
 * (normalized, on the side of the drawn triangle that faces the viewer; double-sided as before).
 */
public final class ModelNormalGlsl {

    private ModelNormalGlsl() {
    }

    /** Vertex attribute location of the octahedral normal (2 x int16, integer attribute). */
    public static final int NORMAL_LOCATION = 4;

    /** The value of both components of a flat-shaded corner's normal (never written by the oct encoder). */
    public static final short FLAT = Short.MIN_VALUE;

    /**
     * Texture units of the skinned normal rings (OpenMason #180, {@link ModelGpuMesh#bindSkinInfluences} binds them):
     * the per-vertex ring ranges, the ring data, the rest positions and the per-vertex skin ranges - above the morph
     * units (33-35). Vertex-stage samplers in a lit model shader: palette, influences, 3 morph, these 4 = 9 (GL 3.3
     * guarantees 16).
     */
    public static final int RING_RANGES_UNIT = 36;
    public static final int RING_DATA_UNIT = 37;
    public static final int REST_POSITIONS_UNIT = 38;
    public static final int SKIN_RANGES_UNIT = 39;
    /** Most ring neighbours a vertex reads (rig.h CR_RING_MAX_NEIGHBORS). */
    public static final int RING_MAX_NEIGHBORS = 16;

    /**
     * Points a lit program's ring samplers at their units and switches the rings off (a draw of a mesh
     * that has them sets {@code u_ringNormals}). Uniforms a program lacks are skipped.
     */
    public static void bindSamplerUnits(com.openmason.engine.rendering.shaders.ShaderProgram program) {
        program.setInt("u_ringRanges", RING_RANGES_UNIT);
        program.setInt("u_ringData", RING_DATA_UNIT);
        program.setInt("u_restPositions", REST_POSITIONS_UNIT);
        program.setInt("u_skinRanges", SKIN_RANGES_UNIT);
        program.setBool("u_ringNormals", false);
    }

    /** Vertex stage: attribute, {@code u_hasNormals}, {@code octDecode}, {@code modelNormalSmooth}, {@code modelWorldNormal}. */
    public static final String VERTEX = ShaderResourceLoader.load("/shaders/model/normal.glsl");

    /** Fragment stage: the varyings and {@code modelShadingNormal(vNormal, vSmooth, worldPos)}. */
    public static final String FRAGMENT = ShaderResourceLoader.load("/shaders/model/shading_normal.glsl");
}
