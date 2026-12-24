package com.openmason.engine.voxel.terrain.frozen;

import com.openmason.engine.rendering.compute.ComputeKernel;
import org.junit.jupiter.api.Test;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertTrue;

/**
 * What the culling kernels take, without a GL context: buffers and uniforms as the native culler sets them, and the
 * std430 records {@link MmsChunkRegion} writes (48-byte meshes) and GL reads (20-byte indirect commands). The plane
 * and pyramid rules are {@link MmsRegionCullTest} and {@link MmsHiZPyramidTest}.
 */
class MmsGpuCullerKernelTest {

    private static String signature(String kernel) {
        return ComputeKernel.signature(MmsGpuCuller.kernelSource(kernel));
    }

    @Test
    void theFrustumKernelTakesMeshesAndWritesCommands() {
        assertEquals("""
            local 64
            buffer 0 meshes
            buffer 1 cmds
            uniform vec4 6 planes
            uniform vec4 0 origin
            uniform uint 0 mesh_count
            """, signature("frustum"));
        String glsl = MmsGpuCuller.kernelSource("frustum");
        int at = -1;
        for (String word : new String[]{"index_count", "instance_count", "first_index", "base_vertex", "base_instance"}) {
            int next = glsl.indexOf("uint " + word + ";");
            assertTrue(next > at, "DrawElementsIndirectCommand's five words, in order: " + word);
            at = next;
        }
    }

    @Test
    void theOcclusionKernelsShareHistoryAndCounters() {
        assertEquals("""
            local 64
            buffer 0 meshes
            buffer 1 cmds
            buffer 2 vis
            buffer 3 stats
            uniform vec4 6 planes
            uniform vec4 0 origin
            uniform uint 0 mesh_count
            uniform uint 0 history
            uniform uint 0 stats_base
            """, signature("early"));
        assertEquals("""
            local 64
            buffer 0 meshes
            buffer 1 cmds
            buffer 2 vis
            buffer 3 pyramid
            buffer 4 stats
            uniform vec4 6 planes
            uniform vec4 4 view_proj
            uniform vec4 0 origin
            uniform uint 0 mesh_count
            uniform uint 0 early_rule
            uniform uint 0 use_pyramid
            uniform uint 0 screen_w
            uniform uint 0 screen_h
            uniform uint 0 levels
            uniform uint 0 stats_base
            """, signature("late"));
        assertTrue(signature("reduce").contains("buffer 0 pyramid\n"));
    }
}
