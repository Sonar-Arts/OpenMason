package com.openmason.engine.rendering.model.draw;

import com.openmason.engine.abi.ModelDrawAbi;
import com.openmason.engine.abi.ModelDrawAbi.mmd_mesh_info;
import com.openmason.engine.rendering.shaders.ShaderProgram;

import java.lang.foreign.Arena;
import java.lang.foreign.MemorySegment;
import java.lang.foreign.ValueLayout;

import static org.lwjgl.opengl.GL33C.*;

/** What a pass that is not the engine's binds to run the model GLSL: a mesh's buffer textures on their units, and the samplers. */
final class HostPass {

    private static final int FIRST_UNIT = ModelDrawAbi.MMD_UNIT_INFLUENCES, TEXTURES = 8;

    private HostPass() {
    }

    /** Points the bound program's samplers at their units, everything switched off. */
    static void samplers(ShaderProgram program) {
        program.setInt("u_jointPalette", JointPaletteTexture.DEFAULT_UNIT);
        program.setInt("u_skinInfluences", ModelSkinGlsl.INFLUENCES_UNIT);
        ModelMorphGlsl.bindSamplerUnits(program);
        ModelNormalGlsl.bindSamplerUnits(program);
    }

    /** Sends the shape keys' weights (null = the defaults) and binds what the mesh has. */
    static void bind(ModelGpuMesh mesh, float[] weights) {
        try (Arena arena = Arena.ofConfined()) {
            MemorySegment w = weights == null ? MemorySegment.NULL : arena.allocateFrom(ValueLayout.JAVA_FLOAT, weights);
            ModelDrawAbi.mmd_mesh_weights(mesh.pointer(), w, weights == null ? 0 : weights.length);
            MemorySegment info = info(arena, mesh);
            for (int t = 0; t < TEXTURES; t++) bind(t, mmd_mesh_info.get_buffer_textures(info, t));
        }
    }

    static void unbind() {
        for (int t = 0; t < TEXTURES; t++) bind(t, 0);
        JointPaletteTexture.unbind(JointPaletteTexture.DEFAULT_UNIT);
    }

    /** {@code MMD_MESH_*}. */
    static int has(ModelGpuMesh mesh) {
        try (Arena arena = Arena.ofConfined()) {
            return mmd_mesh_info.get_has(info(arena, mesh));
        }
    }

    private static MemorySegment info(Arena arena, ModelGpuMesh mesh) {
        MemorySegment info = mmd_mesh_info.allocate(arena);
        ModelDrawAbi.mmd_mesh_info_of(mesh.pointer(), info);
        return info;
    }

    private static void bind(int which, int texture) {
        glActiveTexture(GL_TEXTURE0 + FIRST_UNIT + which);
        glBindTexture(GL_TEXTURE_BUFFER, texture);
        glActiveTexture(GL_TEXTURE0);
    }
}
