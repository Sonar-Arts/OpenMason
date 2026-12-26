package com.openmason.engine.rendering.model.draw;

import com.openmason.engine.rendering.shaders.ShaderResourceLoader;

/**
 * GLSL of morph targets / shape keys (OpenMason #171, rig.h "Morph targets" GPU packing), applied to the REST
 * position and normal BEFORE skinning (Blender's modifier order). Spliced into every model vertex shader as part of
 * {@link ModelSkinGlsl#VERTEX}, so hosts that already splice the skin code get it too; a shader applies it with
 * {@code skinPosition(skin, morphPosition(aPos))} - and {@link ModelNormalGlsl}'s {@code modelWorldNormal} morphs the
 * corner normal itself.
 * <ul>
 *   <li>{@code aMorphRange} ({@link #RANGE_LOCATION}, {@code uvec2}, an INTEGER attribute): the vertex's
 *       {@code (offset, count)} into the records ({@code RigMorphs.Packed#ranges}); a mesh without morphs leaves the
 *       attribute disabled (the generic value's count is 0).</li>
 *   <li>{@code u_morphDeltas} ({@link #DELTAS_UNIT}): {@code GL_RGBA32F} buffer texture, per record
 *       {@code (dx, dy, dz, float(target))}.</li>
 *   <li>{@code u_morphNormalDeltas} ({@link #NORMALS_UNIT}): {@code GL_RGBA32F} buffer texture, per record
 *       {@code (nx, ny, nz, 0)}; read only while {@code u_morphNormals}.</li>
 *   <li>{@code u_morphWeights} ({@link #WEIGHTS_UNIT}): {@code GL_R32F} buffer texture of one CLAMPED weight per
 *       target - the only per-frame upload ({@code ModelGpuMesh.uploadMorphWeights}).</li>
 * </ul>
 * With {@code u_morphed} false (or a vertex without records) both functions return their input unchanged: models
 * without shape keys draw exactly as before. Positions accumulate {@code d += w * delta} in record order, then
 * {@code p + d} - {@code cr_morph_apply}'s float order (equal up to fused multiply-add rounding); a normal with at
 * least one weighted normal delta becomes {@code normalize(n + dn)}.
 *
 * <p>Texture units: the first three above {@link ModelSkinGlsl#INFLUENCES_UNIT} (Stonebreak binds up to 30, the engine
 * 30 = dye mask, 31 = joint palette, 32 = skin influences); GL 3.3 guarantees 48 combined units. Every program that
 * splices this code must point the three samplers at their units even when unused (samplers of different types may not
 * share a unit) - {@link #bindSamplerUnits}.
 */
public final class ModelMorphGlsl {

    private ModelMorphGlsl() {
    }

    /** Vertex attribute location of the per-vertex {@code (offset, count)} uint32 pair (free since rig ABI 3). */
    public static final int RANGE_LOCATION = 3;
    /** Texture unit of the delta buffer texture. */
    public static final int DELTAS_UNIT = 33;
    /** Texture unit of the normal-delta buffer texture. */
    public static final int NORMALS_UNIT = 34;
    /** Texture unit of the per-frame weight buffer texture. */
    public static final int WEIGHTS_UNIT = 35;

    /** Attribute, uniforms, {@code morphPosition(vec3)} and {@code morphNormal(vec3)}. */
    public static final String VERTEX = ShaderResourceLoader.load("/shaders/model/morph.glsl");

    /** Points a bound program's morph samplers at their units and switches morphing off (program init). */
    public static void bindSamplerUnits(com.openmason.engine.rendering.shaders.ShaderProgram program) {
        program.setInt("u_morphDeltas", DELTAS_UNIT);
        program.setInt("u_morphNormalDeltas", NORMALS_UNIT);
        program.setInt("u_morphWeights", WEIGHTS_UNIT);
        program.setBool("u_morphed", false);
        program.setBool("u_morphNormals", false);
    }
}
