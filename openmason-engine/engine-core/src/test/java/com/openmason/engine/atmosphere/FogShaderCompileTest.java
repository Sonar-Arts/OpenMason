package com.openmason.engine.atmosphere;

import com.openmason.engine.rendering.shaders.ShaderResourceLoader;
import org.junit.jupiter.api.Test;

import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.concurrent.TimeUnit;

import static org.junit.jupiter.api.Assertions.assertEquals;
import static org.junit.jupiter.api.Assertions.assertTrue;
import static org.junit.jupiter.api.Assumptions.assumeTrue;

/**
 * The engine's fog include ({@code /shaders/atmosphere/fog.glsl}) compiles under glslangValidator, the reference
 * front end, as a host takes it: on its own in a fragment and in a vertex stage, included twice, and with a host
 * layer. And its block declares {@link MasonAtmosphere#FOG_BLOCK_FLOATS} floats. Skipped when the validator is
 * not on the PATH.
 */
class FogShaderCompileTest {

    private static final String FOG = ShaderResourceLoader.load("/shaders/atmosphere/fog.glsl");

    private static final String USE = """
        in vec3 vPos;
        out vec4 fragColor;
        void main() {
            vec3 to = vPos - masonFogEye();
            vec3 c = masonApplyFog(vec3(0.5), to);
            c += masonFogHorizon(to) * masonFogFar(to) + masonFogMedium(length(to)).rgb + masonFogSky().rgb;
            fragColor = vec4(c, masonFogLayers(to, length(to)) + masonSunsetWeight(normalize(to)));
        }
        """;

    @Test
    void theIncludeCompilesAsAHostTakesIt() throws IOException, InterruptedException {
        assumeTrue(validatorAvailable(), "glslangValidator not on the PATH");
        assertEquals("", validate("#version 330 core\n" + FOG + USE, "frag"), "fragment stage");
        // Included twice (a host's GLSL spliced into an engine stage): the guard keeps one copy.
        assertEquals("", validate("#version 330 core\n" + FOG + FOG + USE, "frag"), "included twice");
        assertEquals("", validate("#version 330 core\n" + FOG + """
            layout (location = 0) in vec3 aPos;
            out vec3 vColor;
            void main() {
                vColor = masonFogMedium(length(aPos)).rgb * masonFogFar(aPos - masonFogEye());
                gl_Position = vec4(aPos, 1.0);
            }
            """, "vert"), "vertex stage");
        assertEquals("", validate("#version 330 core\n#define MASON_FOG_HOST_LAYER\n" + FOG + """
            uniform float uMist;
            bool masonFogHostActive() { return uMist > 0.0; }
            vec3 masonFogHostLayer(vec3 color, vec3 toPoint) { return mix(color, vec3(0.5), uMist); }
            """ + USE, "frag"), "with a host layer");
    }

    @Test
    void theBlockIsSixteenRows() {
        int at = FOG.indexOf("layout(std140) uniform MasonFog {");
        assertTrue(at >= 0, "fog.glsl declares the MasonFog block");
        String block = FOG.substring(at, FOG.indexOf("};", at));
        int rows = block.split("\\bvec4 mf", -1).length - 1;
        assertEquals(MasonAtmosphere.FOG_BLOCK_FLOATS, rows * 4);
    }

    private static boolean validatorAvailable() {
        try {
            Process p = new ProcessBuilder("glslangValidator", "--version").redirectErrorStream(true).start();
            p.getInputStream().readAllBytes();
            return p.waitFor(10, TimeUnit.SECONDS) && p.exitValue() == 0;
        } catch (IOException e) {
            return false;
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
            return false;
        }
    }

    /** "" when {@code source} compiles as that stage, else the validator's output. */
    private static String validate(String source, String stage) throws IOException, InterruptedException {
        Path file = Files.createTempFile("openmason-fog-", "." + stage);
        try {
            Files.writeString(file, source, StandardCharsets.UTF_8);
            Process p = new ProcessBuilder("glslangValidator", file.toString()).redirectErrorStream(true).start();
            String out = new String(p.getInputStream().readAllBytes(), StandardCharsets.UTF_8);
            p.waitFor(60, TimeUnit.SECONDS);
            return p.exitValue() == 0 ? "" : out;
        } finally {
            Files.deleteIfExists(file);
        }
    }
}
