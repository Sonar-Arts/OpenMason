package com.openmason.engine.voxel.mms.mmsCore;

import com.openmason.engine.rendering.water.WaterShaderSource;
import org.junit.jupiter.api.Test;

import java.util.HashMap;
import java.util.Map;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertFalse;
import static org.junit.jupiter.api.Assertions.assertTrue;

/**
 * The voxel water vertex stage against the water surface's fragment stage (GL-free): the two link only if every
 * fragment input is a vertex output of the same type and interpolation, which a driver reports at startup.
 */
class MmsWaterShaderTest {

    private static Map<String, String> declared(String source, String direction) {
        Map<String, String> found = new HashMap<>();
        Matcher m = Pattern.compile("^\\s*((?:flat\\s+)?)" + direction + "\\s+(\\w+)\\s+(\\w+)\\s*;", Pattern.MULTILINE)
            .matcher(source);
        while (m.find()) found.put(m.group(3), (m.group(1).isBlank() ? "" : "flat ") + m.group(2));
        return found;
    }

    @Test
    void theVertexStageFeedsEveryFragmentInput() {
        String vertex = MmsWaterShader.vertexSource();
        assertTrue(vertex.startsWith("#version 330 core"));
        assertFalse(vertex.contains("#include"));
        Map<String, String> outputs = declared(vertex, "out");
        Map<String, String> inputs = declared(WaterShaderSource.fragment(), "in");
        assertFalse(inputs.isEmpty());
        for (Map.Entry<String, String> input : inputs.entrySet()) {
            assertEquals(input.getValue(), outputs.get(input.getKey()),
                "fragment input " + input.getKey() + " is not a matching vertex output");
        }
    }

    @Test
    void theStageReadsThePulledQuadBufferAndTheWaveTable() {
        String vertex = MmsWaterShader.vertexSource();
        assertTrue(vertex.contains("uniform usamplerBuffer " + MmsWaterShader.QUADS_UNIFORM + ";"));
        assertTrue(vertex.contains("uniform vec4 uWave[8];"));
        assertTrue(vertex.contains("uniform float uWavePhase[8];"));
        assertTrue(vertex.contains("uniform int uWaveCount;"));
    }
}
